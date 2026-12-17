// RollUtil (src/rollutil.h): the rolling-start freeze and the restart-by-state follow.
#include "mwt_test.h"
#include "../src/rollutil.h"

using namespace RollUtil;

static FreezeIn Coming() { FreezeIn in; in.stage = 1; in.racingMode = true; in.connected = true; in.pursuitChallenge = true; in.peerComing = true; return in; }

TEST(roll_freeze_only_while_the_peer_is_not_on_the_grid) {
    Freeze f;
    FreezeIn in = Coming();
    CHECK(ShouldFreeze(f, in));
    in.peerOnGrid = true; CHECK(!ShouldFreeze(f, in));      // they are there already: no freeze
    in = Coming(); in.peerComing = false; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.pursuitChallenge = false; CHECK(!ShouldFreeze(f, in));   // a normal race has its grid hold
    in = Coming(); in.nis = true; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.holding = true; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.connected = false; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.startTogether = false; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.stage = 2; CHECK(!ShouldFreeze(f, in));
    in = Coming(); in.racingMode = false; CHECK(!ShouldFreeze(f, in));
}

TEST(roll_freeze_not_twice_per_start) {
    Freeze f; int counter = 0;
    FreezeIn in = Coming();
    CHECK(ShouldFreeze(f, in));
    CHECK(Take(f, counter, 1000));
    CHECK(!ShouldFreeze(f, in));                              // held
    CHECK(Give(f, counter));
    CHECK(!ShouldFreeze(f, in));                              // let go (safety limit): not again in this start
    NewStart(f);
    CHECK(ShouldFreeze(f, in));
}

TEST(roll_freeze_release_reasons) {
    Freeze f; int counter = 0;
    CHECK_EQ((int)ReleaseWhy(f, 1, true, 5000), (int)Keep);   // nothing held
    Take(f, counter, 1000);
    CHECK_EQ((int)ReleaseWhy(f, 1, true, 2000), (int)Keep);
    CHECK_EQ((int)ReleaseWhy(f, 2, true, 2000), (int)Ready);  // g_stage != 1
    CHECK_EQ((int)ReleaseWhy(f, 0, true, 2000), (int)Ready);
    CHECK_EQ((int)ReleaseWhy(f, 1, false, 2000), (int)PeerGone);
    CHECK_EQ((int)ReleaseWhy(f, 1, true, 1000 + kFreezeLimitMs), (int)Keep);
    CHECK_EQ((int)ReleaseWhy(f, 1, true, 1001 + kFreezeLimitMs), (int)SafetyLimit);
    // the tick counter wraps
    Freeze w; w.held = true; w.since = 0xFFFFFF00u;
    CHECK_EQ((int)ReleaseWhy(w, 1, true, 100), (int)Keep);
}

TEST(roll_freeze_counter_balanced) {
    Freeze f; int counter = 0;
    CHECK(Take(f, counter, 1)); CHECK_EQ(counter, 1);
    CHECK(!Take(f, counter, 2)); CHECK_EQ(counter, 1);        // no second request
    counter = 0; Refresh(f, counter); CHECK_EQ(counter, 1);   // a closed menu took ours: put back, not stacked
    Refresh(f, counter); CHECK_EQ(counter, 1);
    CHECK(Give(f, counter)); CHECK_EQ(counter, 0);
    CHECK(!Give(f, counter)); CHECK_EQ(counter, 0);           // never below zero, never twice
    // another request (the start hold's) stays
    counter = 1; Take(f, counter, 3); CHECK_EQ(counter, 2); Give(f, counter); CHECK_EQ(counter, 1);
    Freeze g; counter = 0; Refresh(g, counter); CHECK_EQ(counter, 0);   // not held: nothing is put back
}

static BackIn Over(uint32_t ev) { BackIn b; b.event = ev; return b; }

TEST(peer_back_presses_after_their_message_window) {
    PeerBack p;
    BackIn in = Over(7); in.peerOut = true;
    CHECK_EQ((int)Advance(p, in, 100), (int)None);            // they are out
    in = Over(7); in.peerFresh = true; in.ourOver = true;     // they race it again, our run is over
    CHECK_EQ((int)Advance(p, in, 1000), (int)Started);
    CHECK_EQ((int)Advance(p, in, 2000), (int)Waiting);
    CHECK_EQ((int)Advance(p, in, 2600), (int)Press);
}

TEST(peer_back_does_not_press_while_we_race_on) {
    // 12 Dec #29: Restart pressed, then a finish, must not press Restart while the peer races on
    PeerBack p;
    BackIn in = Over(7); in.peerOut = true; in.restartGen = 1;
    Advance(p, in, 100);                                      // they finished, restart gen 1
    in = Over(7); in.peerFresh = true; in.ourOver = false; in.restartGen = 1;
    CHECK_EQ((int)Advance(p, in, 500), (int)None);            // we still race: nothing waits
    CHECK_EQ(p.backAt, 0u);
    in.restartGen = 2;                                        // we restarted here meanwhile
    CHECK_EQ((int)Advance(p, in, 900), (int)None);
    CHECK_EQ(p.outOf, 0u);                                    // their "out" belongs to the old run: forgotten
    in.ourOver = true;                                        // our new run ends - they race on
    CHECK_EQ((int)Advance(p, in, 5000), (int)None);           // no press
    CHECK_EQ((int)Advance(p, in, 9000), (int)None);
}

TEST(peer_back_wait_cleared_when_results_screen_goes) {
    PeerBack p;
    BackIn in = Over(7); in.peerOut = true; Advance(p, in, 10);
    in = Over(7); in.peerFresh = true; in.ourOver = true;
    CHECK_EQ((int)Advance(p, in, 1000), (int)Started);
    in.ourOver = false;                                       // the results screen closed (a restart here)
    CHECK_EQ((int)Advance(p, in, 1200), (int)None);
    CHECK_EQ(p.backAt, 0u);
    in.ourOver = true;
    CHECK_EQ((int)Advance(p, in, 5000), (int)Started);        // a fresh 1.5 s, not an old one
    CHECK_EQ((int)Advance(p, in, 5100), (int)Waiting);
}

TEST(peer_back_one_press_and_restart_grace) {
    PeerBack p;
    BackIn in = Over(7); in.peerOut = true; Advance(p, in, 10);
    in.peerOut = true; in.justRestarted = true;               // their last "out" just after our restart: not a new run
    p.backAt = 5; CHECK_EQ((int)Advance(p, in, 20), (int)None); CHECK_EQ(p.backAt, 0u);
    in = Over(7); in.peerFresh = true; in.ourOver = true;
    Advance(p, in, 1000); CHECK_EQ((int)Advance(p, in, 2600), (int)Press);
    p.pressed = true;                                         // the caller's one press for everyone
    CHECK_EQ((int)Advance(p, in, 2700), (int)None);
    in = Over(8); in.peerFresh = true; in.ourOver = true;     // another event: not ours
    CHECK_EQ((int)Advance(p, in, 3000), (int)None);
    Reset(p, 0); CHECK_EQ(p.outOf, 0u); CHECK(!p.pressed);
}
