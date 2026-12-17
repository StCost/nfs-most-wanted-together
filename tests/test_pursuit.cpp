// Pursuits in co-op (src/pursuitutil.h): each player has their own pursuit; the other players' cops spot,
// keep seen and bust us, their chases on our minimap, their bars under ours, and the pursuit fields of the state packet.
#include "net_helpers.h"
#include "../src/pursuitutil.h"
#include "../src/tickutil.h"
#include <limits>

using namespace SharedPursuit;

TEST(pursuit_peer_cop_sees_player_uses_local_positions) {
    const float me[3] = { 0, 0, 0 };
    const float nearCop[3] = { 20, 0, 20 };          // ~28 m
    const float farCop[3] = { 80, 0, 0 };
    const float nanPos[3] = { std::numeric_limits<float>::quiet_NaN(), 0, 0 };
    CHECK(PeerCopSeesPlayer(true, true, nearCop, me));
    CHECK(!PeerCopSeesPlayer(true, true, farCop, me));
    CHECK(!PeerCopSeesPlayer(false, true, nearCop, me));     // a traffic car, not a cop
    CHECK(!PeerCopSeesPlayer(true, false, nearCop, me));    // not in a pursuit
    CHECK(!PeerCopSeesPlayer(true, true, nullptr, me));
    CHECK(!PeerCopSeesPlayer(true, true, nearCop, nullptr));
    CHECK(!PeerCopSeesPlayer(true, true, nanPos, me));
    CHECK(PeerCopSeesPlayer(true, true, farCop, me, 100.f));
}

// the other player's cops see us while we are already wanted: chase and cooldown, both directions
TEST(pursuit_peer_cop_spots_wanted_player) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(PeerCopSpotsWanted(true, 30.f, -1.f));               // chasing there, 30 m away, any direction
    CHECK(PeerCopSpotsWanted(true, PEER_COP_SEES_PLAYER_M, 0.f));
    CHECK(!PeerCopSpotsWanted(true, 60.f, 1.f));               // too far
    CHECK(PeerCopSpotsWanted(false, 30.f, 0.5f));              // patrol cop, we are in front: no speeding needed
    CHECK(!PeerCopSpotsWanted(false, 30.f, -0.5f));            // patrol cop, behind it
    CHECK(PeerCopSpotsWanted(false, 10.f, -0.9f));             // right next to it
    CHECK(!PeerCopSpotsWanted(false, 41.f, 1.f));
    CHECK(!PeerCopSpotsWanted(true, nan, 1.f));
    CHECK(!PeerCopSpotsWanted(false, -1.f, 1.f));
    CHECK(!PeerCopSpotsWanted(false, 30.f, nan));              // unknown facing: not seen unless close
}

TEST(pursuit_peer_cop_keeps_us_seen) {
    const uint32_t never = 0xFFFFFFFFu;
    CHECK(PeerCopKeepsUsSeen(true, false, true, true, never));     // their cop next to us: seen (cooldown ends)
    CHECK(!PeerCopKeepsUsSeen(true, false, true, false, never));   // none near: our own cops decide
    CHECK(!PeerCopKeepsUsSeen(false, false, true, true, never));   // not chased: the start-a-pursuit path handles it
    CHECK(!PeerCopKeepsUsSeen(true, true, true, true, never));     // in a hiding spot: not seen
    CHECK(!PeerCopKeepsUsSeen(true, false, false, true, never));   // their cops don't count here (other event, results)
    CHECK(PeerCopKeepsUsSeen(true, false, true, false, 200));      // we rammed one of their cops just now
    CHECK(!PeerCopKeepsUsSeen(true, false, true, false, PEER_COP_HIT_SEEN_MS));
}

TEST(pursuit_patrol_cop_spots_speeding_player) {
    CHECK(PatrolCopSpotsPlayer(30.f, 0.8f, 33.f));            // in front, 120 km/h
    CHECK(!PatrolCopSpotsPlayer(30.f, 0.8f, 20.f));           // 72 km/h: not speeding
    CHECK(!PatrolCopSpotsPlayer(30.f, -0.5f, 33.f));          // behind the cop, not close
    CHECK(PatrolCopSpotsPlayer(10.f, -0.9f, 33.f));           // right next to it: any direction
    CHECK(!PatrolCopSpotsPlayer(45.f, 1.f, 50.f));            // too far
    float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!PatrolCopSpotsPlayer(nan, 1.f, 50.f));
    CHECK(!PatrolCopSpotsPlayer(10.f, 1.f, nan));
    CHECK(!PatrolCopSpotsPlayer(30.f, nan, 33.f));
    CHECK(!PatrolCopSpotsPlayer(30.f, 0.8f, 28.f));           // 101 km/h: under the game's 65 mph
    CHECK(PatrolCopSpotsPlayer(30.f, 0.8f, 5.f, 4.2f));       // heat 4: recognised, no speeding needed
    CHECK(!PatrolCopSpotsPlayer(30.f, 0.8f, 5.f, 3.9f));
    CHECK(!PatrolCopSpotsPlayer(30.f, -0.8f, 5.f, 5.f));      // behind it: not seen
}

TEST(pursuit_cop_goes_after_the_closer_player) {
    CHECK(CopChasesPeer(false, 50.f, 20.f));                  // the other player is clearly closer
    CHECK(!CopChasesPeer(false, 25.f, 20.f));                 // only a little closer: stays on us
    CHECK(!CopChasesPeer(false, 200.f, 70.f));                // the other player too far from the cop
    CHECK(CopChasesPeer(true, 40.f, 50.f));                   // chasing them: keeps at it (hysteresis)
    CHECK(!CopChasesPeer(true, 20.f, 50.f));                  // we are clearly closer now: back on us
    CHECK(!CopChasesPeer(true, 200.f, 95.f));                 // they got away from it
    float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!CopChasesPeer(false, nan, 10.f));
    CHECK(!CopChasesPeer(true, 10.f, nan));
}


TEST(pursuit_partner_cop_fills_the_bust_meter) {
    CHECK(PeerCopPinsUs(5.f, 2.f));
    CHECK(!PeerCopPinsUs(5.f, PEER_COP_BUST_SPEED));       // moving: no bust
    CHECK(!PeerCopPinsUs(PEER_COP_BUST_M + 1.f, 0.f));      // too far
    CHECK(!PeerCopPinsUs(-1.f, 0.f));                       // no cop
    CHECK(PeerCopPinsUs(PEER_COP_BUST_M + 1.f, PEER_COP_BUST_SPEED + 1.f, true));   // pinned: lets go a bit later
    CHECK(!PeerCopPinsUs(PEER_COP_LET_GO_M + 0.1f, 0.f, true));
    CHECK(!PeerCopPinsUs(-1.f, 0.f, true));
    CHECK(MeterWithPeerBust(-0.5f, 0.f) == -0.5f);          // no partner cop: the game's own meter
    CHECK(MeterWithPeerBust(-0.5f, 2.5f) == 0.5f);          // their cop's share
    CHECK(MeterWithPeerBust(0.8f, 2.5f) == 0.8f);           // ours already higher
    CHECK(MeterWithPeerBust(0.f, 10.f) == 0.99f);           // full is the game's own bust
    float t = 0.f;
    for (int i = 0; i < 60; i++) t = PeerCopBustStep(t, true, 0.1f);
    CHECK(t > BUSTED_AT_S);                                 // 6 s pinned: busted
    CHECK(t <= BUSTED_AT_S + 1.f);
    t = 2.f;
    t = PeerCopBustStep(t, false, 0.5f);
    CHECK(t > 0.99f && t < 1.01f);                          // drains twice as fast
    CHECK(PeerCopBustStep(0.f, false, 1.f) == 0.f);
    CHECK(PeerCopBustStep(1.f, true, 10.f) == 1.5f);        // a hitch counts as half a second at most
    CHECK(PeerCopBustStep(1.f, true, 0.f) == 1.f);
}

TEST(pursuit_bar_from_the_game_meter_nan) {
    float nan = std::numeric_limits<float>::quiet_NaN();
    Bar b = BarFromMeter(true, false, false, nan, 0.f, 0.f);
    CHECK_EQ((int)b.kind, 1); CHECK_EQ((int)b.value, 0);
    b = BarFromMeter(true, true, false, -1.f, nan, 60.f);
    CHECK_EQ((int)b.kind, 2); CHECK_EQ((int)b.value, 0);
}

TEST(pursuit_shared_place) {
    using SharedPursuit::Where; using SharedPursuit::Place; using SharedPursuit::SharedPlace;
    Where roam{ true, 0, false }, ev{ true, 0x7E8EDB81u, true }, other{ true, 0x12345678u, true };
    Where menu{ false, 0, false }, racingNoEvent{ true, 0, true };
    CHECK(SharedPlace(roam, roam) == Place::FreeRoam);
    CHECK(SharedPlace(ev, ev) == Place::SameEvent);                // the same Challenge Series / career event
    CHECK(SharedPlace(ev, other) == Place::None);                  // different events: solo
    CHECK(SharedPlace(ev, roam) == Place::None);                   // one in an event, one roaming
    CHECK(SharedPlace(roam, ev) == Place::None);
    CHECK(SharedPlace(ev, menu) == Place::None);                   // the other one is in a menu / loading
    CHECK(SharedPlace(menu, menu) == Place::None);
    CHECK(SharedPlace(roam, racingNoEvent) == Place::None);
    Where evLoading{ false, 0x7E8EDB81u, true };
    CHECK(SharedPlace(ev, evLoading) == Place::None);              // same event, but not in game yet
}

TEST(pursuit_peer_bars_in_events) {
    CHECK(!EventHidesPeerBars(false, false));   // free roam: shown
    CHECK(EventHidesPeerBars(true, false));     // a race with cops: the game hides the police HUD
    CHECK(!EventHidesPeerBars(true, true));     // a Challenge Series pursuit: shown as in free roam
    CHECK(!EventHidesPeerBars(false, true));
}

TEST(pursuit_remote_cops_chase_us_in_free_roam_and_pursuit_challenges) {
    using SharedPursuit::Place; using SharedPursuit::OpenWorldShared;
    CHECK(OpenWorldShared(true, Place::FreeRoam, false));
    CHECK(OpenWorldShared(true, Place::None, false));                 // free roam here (as before)
    CHECK(OpenWorldShared(false, Place::SameEvent, true));            // both in the same pursuit challenge
    CHECK(!OpenWorldShared(false, Place::SameEvent, false));          // a race with cops: not open world (their cops: PeerCopsEngage)
    CHECK(!OpenWorldShared(false, Place::None, true));                // the other one isn't in it
}
TEST(pursuit_frozen_on_the_results_screen) {
    using SharedPursuit::PursuitFrozenForResults;
    CHECK(PursuitFrozenForResults(true, true, false));                // won / finished: our car is the AI's
    CHECK(PursuitFrozenForResults(true, false, true));                // a PostRace screen is up
    CHECK(PursuitFrozenForResults(false, false, true));
    CHECK(!PursuitFrozenForResults(true, false, false));              // still racing / chased
    CHECK(!PursuitFrozenForResults(false, true, false));              // free roam: a stale flag means nothing
}

// ---- the other player's cops in any event both are in -------------------------------------------
TEST(pursuit_peer_cops_engage_us_in_the_same_event) {
    using SharedPursuit::Place; using SharedPursuit::PeerCopsEngage;
    CHECK(PeerCopsEngage(true, Place::FreeRoam, false, false, false));     // free roam as before
    CHECK(PeerCopsEngage(true, Place::SameEvent, false, false, false));    // a pursuit challenge as before
    CHECK(PeerCopsEngage(false, Place::SameEvent, false, false, false));   // a tollbooth with cops: now too
    CHECK(!PeerCopsEngage(false, Place::None, false, false, false));       // they are in another event / a menu
    CHECK(!PeerCopsEngage(false, Place::SameEvent, true, false, false));   // results screen
    CHECK(!PeerCopsEngage(true, Place::FreeRoam, false, true, false));     // a cutscene
    CHECK(!PeerCopsEngage(false, Place::SameEvent, false, false, true));   // the event is still loading / its intro
    CHECK(PeerCopsEngage(true, Place::FreeRoam, false, false, true));      // (a stale race stage means nothing in free roam)
}
TEST(pursuit_peer_cops_on_map_like_ours) {
    using namespace SharedPursuit;
    CHECK(!PeerCopOnOurMap(false, false, true, 0));               // not chased: none (they stayed after an escape)
    CHECK(!PeerCopOnOurMap(false, true, false, 0));               // chased, but this cop never saw us
    CHECK(PeerCopOnOurMap(false, true, true, 1000));              // engaged
    CHECK(!PeerCopOnOurMap(false, true, true, PEER_COP_ENGAGED_MS + 1));   // lost us long ago
    CHECK(PeerCopOnOurMap(true, false, false, 0));                // the game shows every cop (debug)
}

TEST(pursuit_partner_meter_fill_matches_the_game) {
    using namespace SharedPursuit;
    CHECK_NEAR(MeterV(-100), 1.f, 1e-6f);                 // busted end of the bar: the meter's +1
    CHECK_NEAR(MeterV(100), -1.f, 1e-6f);
    CHECK_NEAR(MeterV(500), -1.f, 1e-6f);                 // clamped
    ChaseFill z = ChaseMeterFill(0.f);
    CHECK(z.midPulse); CHECK(!z.bustAlert); CHECK(!z.evadeAlert);
    CHECK_NEAR(z.bustFar + z.bustNear + z.evadeNear + z.evadeFar, 0.f, 1e-6f);
    CHECK(!ChaseMeterFill(0.1f).midPulse);                // the game: pulse only while |v| < 0.1
    CHECK(!ChaseMeterFill(-0.1f).midPulse);
    ChaseFill b = ChaseMeterFill(0.75f);
    CHECK_NEAR(b.bustFar, 0.5f, 1e-6f); CHECK_NEAR(b.bustNear, 0.9f, 1e-6f); CHECK(b.bustAlert);
    CHECK_NEAR(b.evadeNear, 0.f, 1e-6f);
    ChaseFill e = ChaseMeterFill(-0.3f);
    CHECK_NEAR(e.evadeNear, 0.5f, 1e-5f); CHECK_NEAR(e.evadeFar, 0.f, 1e-6f); CHECK(!e.evadeAlert);
    ChaseFill f = ChaseMeterFill(-1.f);
    CHECK_NEAR(f.evadeNear, 1.f, 1e-6f); CHECK_NEAR(f.evadeFar, 1.f, 1e-6f); CHECK(f.evadeAlert);
}

TEST(pursuit_partner_meter_follows_smoothly) {
    using namespace SharedPursuit;
    CHECK_NEAR(FollowValue(0.f, 1.f, 0.f, 12.f), 0.f, 1e-6f);        // no time: no step
    float v = FollowValue(0.f, 1.f, 0.016f, 12.f);
    CHECK(v > 0.15f && v < 0.25f);                                    // one frame: part of the way
    CHECK_NEAR(FollowValue(0.f, 1.f, 1.f, 12.f), 1.f, 1e-6f);        // a long gap: there at once
    CHECK_NEAR(FollowValue(0.998f, 1.f, 0.016f, 12.f), 1.f, 1e-6f);  // lands exactly
}

TEST(pursuit_bar_from_the_game_meter) {
    using namespace SharedPursuit;
    Bar a = BarFromMeter(false, false, false, 0.5f, 0.f, 0.f); CHECK_EQ((int)a.kind, 0);
    Bar b = BarFromMeter(true, false, false, 0.3f, 0.f, 0.f);  CHECK_EQ((int)b.kind, 1); CHECK_EQ((int)b.value, -30);   // towards busted
    Bar c = BarFromMeter(true, false, true, 0.2f, 0.f, 0.f);   CHECK_EQ((int)c.value, -100);                         // busted: full
    Bar d = BarFromMeter(true, false, false, -0.6f, 0.f, 0.f); CHECK_EQ((int)d.value, 60);                           // towards evade
    Bar e = BarFromMeter(true, false, false, 1.4f, 0.f, 0.f);  CHECK_EQ((int)e.value, -99);                          // capped at 0.99
    Bar f = BarFromMeter(true, true, false, -1.f, 30.f, 60.f); CHECK_EQ((int)f.kind, 2); CHECK_EQ((int)f.value, 50); // cooldown
    Bar g = BarFromMeter(true, false, false, -1.f, 0.f, 0.f);  CHECK_EQ((int)g.kind, 1); CHECK_EQ((int)g.value, 100);  // -1 in the chase: full evade (not yet cooling)
    CHECK_NEAR(MeterV(b.value), 0.3f, 1e-6f);
}

TEST(tick_deadlines_work_past_24_days_of_uptime) {
    const uint32_t late = 0x90000000u;                 // GetTickCount after ~28 days
    CHECK(Tick::Due(late, 0));                         // never set: due
    CHECK(Tick::Due(5, 0));
    CHECK(!Tick::Due(late, late + 500));
    CHECK(Tick::Due(late + 500, late + 500));
    CHECK(Tick::Due(10, 0xFFFFFF00u));                 // across the wrap
    CHECK(!Tick::Before(late, 0));                     // no hold set
    CHECK(!Tick::Before(5, 0));
    CHECK(Tick::Before(late, late + 1000));
    CHECK(!Tick::Before(late + 1000, late + 1000));
    CHECK(Tick::Before(0xFFFFFF00u, 10));              // across the wrap
}


TEST(tick_every_is_due_once_per_period) {
    uint32_t next = 0;
    CHECK(Tick::Every(1000, next, 100));               // the first look at once
    CHECK(!Tick::Every(1050, next, 100));
    CHECK(Tick::Every(1101, next, 100));
    next = 0;
    CHECK(Tick::Every(0xFFFFFFF0u, next, 100));        // across the wrap
    CHECK(!Tick::Every(20, next, 100));
    CHECK(Tick::Every(90, next, 100));
}

TEST(tick_every_first_call_and_wrap) {
    uint32_t next = 0;
    CHECK(Tick::Every(0, next, 250));                  // the very first call at tick 0 is due, and arms the timer
    CHECK(next != 0);                                  // (never 0 again: 0 means "not looked yet")
    CHECK(!Tick::Every(249, next, 250));
    CHECK(Tick::Every(251, next, 250));
    // next armed before the wrap, now after it
    next = 0;
    CHECK(Tick::Every(0xFFFFFF00u, next, 250));        // next = 0xFFFFFFFA | 1
    CHECK(!Tick::Every(0xFFFFFFF0u, next, 250));
    CHECK(!Tick::Every(0xFFFFFFF8u, next, 250));
    CHECK(Tick::Every(0xFFFFFFFBu, next, 250));
    CHECK(!Tick::Every(5, next, 250));                 // wrapped, a new period running
    CHECK(Tick::Every(0xFFFFFFFAu + 260u, next, 250));
    // an armed value of exactly 0 after the wrap must not look like "never looked"
    next = 0; Tick::Every(0xFFFFFF06u, next, 250);     // next would be 0x00000000 | 1
    CHECK(next == 1u);
    CHECK(!Tick::Every(0xFFFFFFFFu, next, 250));
    CHECK(Tick::Every(1, next, 250));
}

TEST(pursuit_backup_timer_moves_with_the_bars) {
    using namespace SharedPursuit;
    CHECK_NEAR(BackupDown(0, OwnGap(0)), 0.f, 1e-6);             // no other bars: in its own place
    // one other player: it moves (1.10.10 left it in place, between our strip and theirs)
    float g1 = OwnGap(1);
    CHECK_NEAR(g1, kBarGap, 1e-6);
    CHECK_NEAR(BackupDown(1, g1), kBarThinH + kBarGap, 1e-5);
    // every count: below the last strip, by its own distance while there is room and by at least a gap after
    for (int m = 1; m <= 7; ++m) {
        float g = OwnGap(m), d = BackupDown(m, g);
        float lastBottom = StripDown(m, g) + kBarThinH;
        CHECK(d > 0.f);
        CHECK(d <= kBackupRoom + 1e-5f);
        CHECK(kBackupAt + d - lastBottom >= g - 1e-4f);
        if (d < kBackupRoom) CHECK_NEAR(kBackupAt + d - lastBottom, kBackupAt - kBarFull, 1e-4);
        CHECK(BackupDown(m, g) >= BackupDown(m - 1, OwnGap(m - 1)));   // more players: never higher
    }
    CHECK_NEAR(OwnGap(7), 1.3125f, 1e-4);
}

// our COOLDOWN meter: the other players' strips stack up from ours, a gap apart, none on it or under it
TEST(pursuit_strips_above_our_cooldown) {
    CHECK_EQ(StripUp(0, kBarGap), 0.f);
    for (int k = 1; k <= 7; ++k)
        CHECK_NEAR(StripUp(k - 1, kBarGap) - (StripUp(k, kBarGap) + kBarThinH), kBarGap, 1e-5);
}

TEST(pursuit_state_fields_round_trip) {
    th::NetFixture f(true);
    th::Connect();
    StatePacket p = th::MakeState(5, 1.0f, 10, 0);
    p.s.pursuitFlags = PURSUIT_ACTIVE | PURSUIT_SEEN; p.s.pursuitBar = -40; p.s.pursuitBarKind = 1;
    th::Inject(p);
    const Net::Snapshot& l = Net::Latest();
    REQUIRE(l.valid);
    CHECK_EQ(l.s.pursuitFlags, PURSUIT_ACTIVE | PURSUIT_SEEN);
    CHECK_EQ(l.s.pursuitBar, -40);
    CHECK_EQ(l.s.pursuitBarKind, 1);
}

TEST(pursuit_state_bad_fields_are_dropped) {
    th::NetFixture f(true);
    th::Connect();
    StatePacket good = th::MakeState(5, 1.0f, 10, 0);
    good.s.pursuitFlags = PURSUIT_ACTIVE | PURSUIT_COOLDOWN;
    th::Inject(good);
    StatePacket bad = th::MakeState(6, 1.1f, 11, 0);
    bad.s.pursuitFlags = 32;                              // an unknown flag: refused
    th::Inject(bad);
    bad = th::MakeState(7, 1.2f, 12, 0);
    bad.s.pursuitBar = 101;                               // a bar past its end: refused too
    th::Inject(bad);
    CHECK_EQ(Net::Latest().seq, 5);
    CHECK_EQ(Net::Latest().s.pursuitFlags, PURSUIT_ACTIVE | PURSUIT_COOLDOWN);
}

TEST(own_pursuits_chasing_cop_notices_drivers_not_parked_cars) {
    CHECK(!ChasingCopNotices(0.f, 1.f));                       // heat 1, parked - ignored
    CHECK(!ChasingCopNotices(4.f, 1.9f));                      // crawling at heat 1.9: ignored
    CHECK(ChasingCopNotices(5.f, 1.f));                        // driving (18 km/h): noticed
    CHECK(ChasingCopNotices(33.f, 1.f));                       // speeding: noticed
    CHECK(ChasingCopNotices(0.f, 2.f));                        // heat 2: recognised standing still
    float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!ChasingCopNotices(nan, 3.f));
    CHECK(!ChasingCopNotices(10.f, nan));
}

TEST(own_pursuits_map_shows_their_chasing_cops_to_a_free_player) {
    CHECK(PeerCopOnMap(false, false, false, 0xFFFFFFFFu, true));    // not chased: their chasing cop shown
    CHECK(!PeerCopOnMap(false, false, false, 0xFFFFFFFFu, false));  // not chased: a patrol cop not
    CHECK(PeerCopOnMap(false, true, true, 1000, false));            // chased and it saw us: as our own
    CHECK(!PeerCopOnMap(false, true, true, PEER_COP_ENGAGED_MS + 1, false));   // ...not for long after
    CHECK(PeerCopOnMap(true, false, false, 0xFFFFFFFFu, false));    // the game's show-all switch
}

TEST(own_pursuits_bars_only_while_we_are_chased) {
    CHECK(!PeerBarsShown(0));
    CHECK(PeerBarsShown(1));
    CHECK(PeerBarsShown(2));
    CHECK(PeerBarsShown(3));
}

TEST(pursuit_peer_cooldown_fill) {
    CoolFill f = CooldownFill(0, 48.f, 54.f);
    CHECK_EQ(f.near_, 0.f); CHECK_EQ(f.far_, 0.f);
    f = CooldownFill(100, 48.f, 54.f);
    CHECK_EQ(f.near_, 1.f); CHECK_EQ(f.far_, 1.f);
    f = CooldownFill(47, 48.f, 54.f);                  // 47% of 102 = 47.9: the near segment almost full, far empty
    CHECK(f.near_ > 0.99f && f.near_ <= 1.f); CHECK_EQ(f.far_, 0.f);
    f = CooldownFill(75, 48.f, 54.f);                  // 76.5 of 102: near full, far half
    CHECK_EQ(f.near_, 1.f); CHECK(f.far_ > 0.52f && f.far_ < 0.53f);
    f = CooldownFill(-20, 48.f, 54.f); CHECK_EQ(f.near_, 0.f);   // out of range: clamped
    f = CooldownFill(127, 48.f, 54.f); CHECK_EQ(f.far_, 1.f);
}
