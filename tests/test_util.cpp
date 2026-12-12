// Pure helpers from src/netutil.h: names, traffic ids, race traffic binding, interpolation math, validation.
#include "net_helpers.h"
#include "../src/hitutil.h"
#include "../src/padutil.h"
#include "../src/autosaveutil.h"
#include "../src/quickraceutil.h"
#include "../src/dragsteerutil.h"
#include "../src/modeutil.h"
#include "../src/qrcarutil.h"
#include <limits>

using namespace NetUtil;

TEST(util_event_cop_spot_guard) {
    using namespace NetUtil;
    EventCopSpotGuard g;
    CHECK(!g.Refuse(false, 0));                        // a clear spot: fine
    CHECK(g.Refuse(true, 100));                        // in front of a player: refused
    for (int i = 1; i < EventCopSpotGuard::MAX_STREAK; ++i) CHECK(g.Refuse(true, 100 + i));
    CHECK(!g.Refuse(true, 300));                       // too many in a row: this one goes through
    CHECK(g.Refuse(true, 400));                        // and the count starts over
    CHECK(!g.Refuse(false, 500));
    EventCopSpotGuard t;
    CHECK(t.Refuse(true, 1000));
    CHECK(t.Refuse(true, 1000 + EventCopSpotGuard::MAX_MS));
    CHECK(!t.Refuse(true, 1001 + EventCopSpotGuard::MAX_MS));   // refused for too long
    EventCopSpotGuard w;                               // GetTickCount wraps
    CHECK(w.Refuse(true, 0xFFFFFF00u));
    CHECK(w.Refuse(true, 0x00000010u));
}

TEST(util_pad_connected_mid_game_keeps_player_bindings) {
    using namespace PadUtil;
    static_assert(kTableSize == 0xF70, "the game's table: 0x91F418 .. 0x920388");
    static_assert(kProfileBytes == 19 * 0x34, "the profile stores 19 entries");
    static uint8_t before[kTableSize], table[kTableSize];
    memset(before, 0x11, sizeof(before));             // the player's bindings + "no pad" defaults
    memset(table, 0x22, sizeof(table));               // after the new pad's defaults
    KeepProfileEntries(table, before);
    for (size_t i = 0; i < kProfileEntries; ++i) {
        CHECK(table[i * kEntrySize] == 0x22 && table[i * kEntrySize + 3] == 0x22);         // not stored: the pad's
        CHECK(table[i * kEntrySize + 4] == 0x11 && table[i * kEntrySize + 0x33] == 0x11);  // stored: the player's
    }
    CHECK(table[kProfileBytes] == 0x22 && table[kTableSize - 1] == 0x22);   // d-pad, menus: the pad's
    uint32_t owner = 0xAAAA0001; bool ran = false;
    RunDefaultsKeepingOwner(owner, [&] { ran = true; owner = 0xBBBB0002; });   // the defaults note the new pad
    CHECK(ran && owner == 0xAAAA0001);                                         // the bindings' owner is put back
}

TEST(util_autosave_waits_for_calm_free_roam) {
    using namespace AutoSaveUtil;
    CHECK(EventEnded(0x1234, 0)); CHECK(EventEnded(0x1234, 0x5678));   // free roam, or straight into another event
    CHECK(!EventEnded(0, 0)); CHECK(!EventEnded(0, 0x1234)); CHECK(!EventEnded(0x1234, 0x1234));   // a restart keeps the hash
    CHECK(PursuitEnded(0, -1)); CHECK(PursuitEnded(3, -1)); CHECK(!PursuitEnded(-1, -1)); CHECK(!PursuitEnded(-2, -1)); CHECK(!PursuitEnded(-1, 0));
    Gate g;
    CHECK(!g.Due(true, true, 1000));                    // nothing to save
    g.Note("an event");
    CHECK(!g.Due(true, false, 2000));                   // still on a results screen / in a pursuit
    CHECK(!g.Due(true, true, 3000));                    // calm from now
    CHECK(!g.Due(true, true, 3000 + kCalmMs - 1));
    CHECK(g.Due(true, true, 3000 + kCalmMs));           // calm long enough: save
    CHECK_STR(g.reason, "an event");
    g.Done(false, 3000 + kCalmMs);                      // the memory card wasn't ready: still due
    CHECK(!g.Due(true, true, 3000 + kCalmMs + 10));
    uint32_t t0 = 3000 + 2 * kCalmMs;
    CHECK(g.Due(true, true, t0));                       // tried again after the calm time
    g.Done(true, t0);
    CHECK(!g.Due(true, true, t0 + 10));                 // once
    g.Note("a pursuit"); g.Note("a milestone");         // the first reason is kept
    CHECK_STR(g.reason, "a pursuit");
    CHECK(!g.Due(true, true, t0 + kMinGapMs - 1));      // too soon after the last save
    CHECK(g.Due(true, true, t0 + kMinGapMs));
    g.Done(true, t0 + kMinGapMs);
    g.Note("an event");
    CHECK(!g.Due(false, true, t0 + 3 * kMinGapMs));     // option off: dropped
    CHECK(!g.Due(true, true, t0 + 4 * kMinGapMs));
    Gate w; w.Note("x");                                // GetTickCount wraps
    CHECK(!w.Due(true, true, 0xFFFFFF00u));
    CHECK(w.Due(true, true, 0xFFFFFF00u + kCalmMs));
}

TEST(util_quick_race_settings) {
    using namespace QuickRace;
    uint8_t s[kSize] = {};
    s[kLaps] = 3; s[kOpp] = 3; s[kDiff] = 1; s[kTraffic] = 2; s[kCatchUp] = 1; s[kCops] = 0; s[kDir] = 1;
    CHECK(Valid(s));
    char d[128]; Describe(s, d, sizeof(d));
    CHECK_STR(d, "3 lap(s), 3 opponent(s), medium, traffic 2, catch-up on, cops off, reversed");
    uint8_t b[kSize]; memcpy(b, s, kSize); b[kLaps] = 0; CHECK(Valid(b));          // a sprint has no laps
    b[kLaps] = 11; CHECK(!Valid(b));
    memcpy(b, s, kSize); b[kDiff] = 3; CHECK(!Valid(b));
    memcpy(b, s, kSize); b[kTraffic] = 9; CHECK(!Valid(b));
    memcpy(b, s, kSize); b[kCops] = 2; CHECK(!Valid(b));
    CHECK(!Valid(nullptr));
}

TEST(util_quick_race_store) {
    using namespace QuickRace;
    uint8_t a[kSize] = {}, c[kSize] = {}, out[kSize];
    a[kLaps] = 2; c[kLaps] = 5;
    Store st;
    CHECK(!st.ForSend(0x11, 0, out)); CHECK(!st.ForJoin(0x11, out));
    st.SetOwn(0x11, a);
    CHECK(st.ForSend(0x11, 0, out) && out[kLaps] == 2);
    CHECK(!st.ForSend(0x11, 2, out));                  // a career invitation carries none
    CHECK(!st.ForJoin(0x11, out));                     // our own block is never used to join
    st.ClearOwn();
    CHECK(!st.ForSend(0x11, 0, out));                  // our race is over
    st.Received(0x22, c);
    CHECK(st.ForJoin(0x22, out) && out[kLaps] == 5);
    CHECK(st.ForSend(0x22, 0, out) && out[kLaps] == 5);  // the host passes it on
    st.Received(0x22, nullptr);                        // a later invitation for it without settings
    CHECK(!st.ForJoin(0x22, out));
    for (uint32_t h = 1; h <= 4; ++h) st.Received(h, c);
    st.Received(0x33, a);                              // the oldest of 4 goes
    CHECK(st.ForJoin(0x33, out) && out[kLaps] == 2);
    CHECK(!st.ForJoin(1, out)); CHECK(st.ForJoin(4, out));
}

TEST(util_drag_steer_patch_state) {
    using namespace DragSteerUtil;
    CHECK(ShouldPatch(Unknown, true, false));          // on at start: patch
    CHECK(!ShouldPatch(Unknown, false, false));        // off at start: nothing to do
    CHECK(!ShouldPatch(Lanes, true, true));            // switched on in a race: waits
    CHECK(ShouldPatch(Lanes, true, false));
    CHECK(!ShouldPatch(Free, true, false));
    CHECK(ShouldPatch(Free, false, false));
    CHECK(!ShouldPatch(Failed, true, false));
    CHECK_EQ(After(Lanes, true, true), (int)Free);
    CHECK_EQ(After(Free, false, true), (int)Lanes);
    CHECK_EQ(After(Lanes, true, false), (int)Failed);
}

TEST(util_drag_handling_style) {
    using namespace DragSteerUtil;
    CHECK_EQ(PhysicsStyle(kDriverStyleDrag, true, true), kDriverStyleRacing);   // our car, free steering: normal handling
    CHECK_EQ(PhysicsStyle(kDriverStyleDrag, true, false), kDriverStyleDrag);    // the AI's lane racers keep drag handling
    CHECK_EQ(PhysicsStyle(kDriverStyleDrag, false, true), kDriverStyleDrag);    // the game's lanes: the game's handling
    CHECK_EQ(PhysicsStyle(kDriverStyleRacing, true, true), kDriverStyleRacing);
    CHECK_EQ(PhysicsStyle(2, true, true), 2);                                   // any other style untouched
}

TEST(util_mirror_reused_for_a_new_car) {
    using namespace NetUtil;
    auto in = [](float jump, double dt) { MirrorReuseIn x; x.jumpM = jump; x.dtMs = dt; x.packetMs = 1000; return x; };
    CHECK(!MirrorReused(in(0.f, 100)));
    CHECK(!MirrorReused(in(10.f, 100)));                  // 100 m/s: a very fast car, still the same one
    CHECK(!MirrorReused(in(60.f, 750)));                  // a rotated cop at 290 km/h between two of their packets
    CHECK(!MirrorReused(in(25.f, 300)));
    CHECK(MirrorReused(in(400.f, 300)));                  // re-used far away
    CHECK(MirrorReused(in(150.f, 500)));                  // 300 m/s
    CHECK(!MirrorReused(in(150.f, 0)));                   // no time between them: unknown
    CHECK(!MirrorReused(in(NAN, 300)));
    MirrorReuseIn w = in(400.f, 300); w.ownerWreck = true;     CHECK(!MirrorReused(w));   // still their wreck
    MirrorReuseIn b = in(0.f, 300); b.prevOwnerWreck = true;   CHECK(MirrorReused(b));    // a wreck there, now not: a new car in the same place
    MirrorReuseIn r = in(400.f, 300); r.racer = true;          CHECK(!MirrorReused(r));   // a player's racer: never
    MirrorReuseIn o = in(400.f, 300); o.repairedForMs = 1000;  CHECK(!MirrorReused(o));   // once per packet
    o.packetMs = 1100;                                         CHECK(MirrorReused(o));
}

TEST(util_slot_memory_gives_old_slot_back) {
    SlotMemory m;
    bool used[MAX_PLAYERS] = { true, true, false, false, false, false, false, false };
    CHECK_EQ(m.Pick("B", used, 2, 0), 2);           // nothing kept: the first free slot
    m.Remember(2, "B", 1000);
    CHECK_EQ(m.Pick("D", used, 2, 2000), 3);        // a new player skips B's slot
    CHECK_EQ(m.Pick("B", used, 2, 2000), 2);        // B comes back to it
    used[3] = true;
    m.Remember(4, "E", 1000);
    CHECK_EQ(m.Pick("E", used, 2, 5000), 4);
    CHECK_EQ(m.Pick("F", used, 2, 5000), 5);
    CHECK_EQ(m.Pick("B", used, 2, 1000 + SlotMemory::KEEP_MS), 2);   // expired: free for anyone
    CHECK_EQ(m.Pick("F", used, 2, 1000 + SlotMemory::KEEP_MS), 2);
    for (int k = 5; k < MAX_PLAYERS; ++k) used[k] = true;
    CHECK_EQ(m.Pick("F", used, 2, 5000), 2);        // only kept slots left: room beats the reservation
    used[2] = used[4] = true;
    CHECK_EQ(m.Pick("B", used, 2, 5000), -1);       // full
    m.Forget(2);
    CHECK(!m.Kept(2, 2000));
    m.Remember(6, "", 1000);                         // no name: nothing to match
    CHECK(!m.Kept(6, 2000));
}

TEST(util_slot_memory_kept_for_its_own_name_only) {
    SlotMemory m;
    m.Remember(3, "Bob", 1000);
    CHECK(m.KeptFor(3, "Bob", 2000));
    CHECK(!m.KeptFor(3, "Dan", 2000));              // a stranger in a kept slot did not come back
    CHECK(!m.KeptFor(3, "", 2000));
    CHECK(!m.KeptFor(4, "Bob", 2000));
    CHECK(!m.KeptFor(3, "Bob", 1000 + SlotMemory::KEEP_MS));
}

TEST(util_event_players_decided_once) {
    EventPlayers e;
    CHECK_EQ(e.Get(7, 0), -1);
    e.Set(7, 3, 1000);
    CHECK_EQ(e.Get(7, 2000), 3);
    CHECK_EQ(e.Get(8, 2000), -1);                   // another event: not decided
    e.Take(7, 2, 2000, false);                      // host: a client's copy doesn't change ours
    CHECK_EQ(e.Get(7, 2000), 3);
    e.Take(7, 2, 2000, true);                       // client: the host's wins
    CHECK_EQ(e.Get(7, 2000), 2);
    e.Take(9, 4, 2000, false);                      // host: a client's event it has no count for
    CHECK_EQ(e.Get(9, 2000), 4);
    CHECK_EQ(e.Get(9, 2000 + EventPlayers::KEEP_MS), -1);
    CHECK_EQ(EventPlayersFromWire(EventPlayersToWire(5)), 5);
    CHECK_EQ(EventPlayersFromWire(EventPlayersToWire(0)), 0);
    CHECK_EQ(EventPlayersFromWire(0), -1);          // an older build
    CHECK_EQ(EventPlayersToWire(-1), 0);
}

TEST(util_hud_name_truncates_to_15) {
    char buf[32];
    memset(buf, 'x', sizeof(buf));
    CopyHudName(buf, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    CHECK_STR(buf, "ABCDEFGHIJKLMNO");               // 15 characters
    CHECK_EQ(strlen(buf), 15);
    CHECK_EQ(buf[16], 'x');                          // nothing written past the 16-byte slot

    CopyHudName(buf, "Short");
    CHECK_STR(buf, "Short");
    CopyHudName(buf, "123456789012345");             // exactly 15 fits
    CHECK_STR(buf, "123456789012345");
    CopyHudName(buf, "");
    CHECK_STR(buf, "");
    CopyHudName(buf, nullptr);
    CHECK_STR(buf, "");
}

TEST(util_traffic_id_scheme) {
    CHECK_EQ(CLIENT_ID_BIT, 0x8000);
    // host ids go out as they are, client ids carry bit 15
    CHECK_EQ(TrafficWireId(5, true), 5);
    CHECK_EQ(TrafficWireId(5, false), 0x8005);
    CHECK(!TrafficIdIsClients(5));
    CHECK(TrafficIdIsClients(0x8005));
    // each side mirrors only the other side's cars
    CHECK(TrafficIdAccepted(0x8005, /*weAreHost*/ true));
    CHECK(!TrafficIdAccepted(5, true));
    CHECK(TrafficIdAccepted(5, false));
    CHECK(!TrafficIdAccepted(0x8005, false));
    // a car never comes back to its owner as a mirror
    for (uint16_t id : { (uint16_t)1, (uint16_t)77, (uint16_t)0x7FFF }) {
        CHECK(!TrafficIdAccepted(TrafficWireId(id, true), true));
        CHECK(!TrafficIdAccepted(TrafficWireId(id, false), false));
        CHECK(TrafficIdAccepted(TrafficWireId(id, true), false));
        CHECK(TrafficIdAccepted(TrafficWireId(id, false), true));
    }
}

TEST(util_traffic_id_allocation_wraps) {
    CHECK_EQ(NextTrafficLocalId(1), 2);
    CHECK_EQ(NextTrafficLocalId(0x7FFE), 0x7FFF);
    CHECK_EQ(NextTrafficLocalId(0x7FFF), 1);         // wraps before the client bit, skipping 0
    CHECK_EQ(NextTrafficLocalId(0xFFFF), 1);
    uint16_t id = 1;
    for (int i = 0; i < 70000; ++i) {
        id = NextTrafficLocalId(id);
        if (id == 0 || (id & CLIENT_ID_BIT)) { CHECK(!"local id left 1..0x7FFF"); break; }
    }
}

// Cars the game has put away (un-spawned, still loading at the origin, a sleeping cop) are not sent; the
// car the game makes of one later is a new car for the other game (flicker report, 1.15.0).
TEST(util_put_away_cars_not_sent_and_get_a_new_id) {
    CHECK(OwnedCarSendable(0, true));                // traffic in the world
    CHECK(OwnedCarSendable(1, true));                // a cop in the world
    CHECK(!OwnedCarSendable(0, false));              // traffic put away: not in the owner's world
    CHECK(!OwnedCarSendable(1, false));              // a sleeping cop
    CHECK(OwnedCarSendable(2, false));               // a race opponent is always sent
    CHECK(OwnedCarSendable(3, false));

    struct Slot { const char* iv; uint16_t id; };
    Slot s[3] = {};
    uint16_t next = 1;
    const char* a = "a"; const char* b = "b"; const char* c = "c"; const char* d = "d";
    const char* gone = nullptr;                      // the car that left the world
    auto inWorld = [&](const char* k) { return k != gone; };
    CHECK_EQ(OwnedIdFor(s, 3, next, a, inWorld), 1);
    CHECK_EQ(OwnedIdFor(s, 3, next, b, inWorld), 2);
    CHECK_EQ(OwnedIdFor(s, 3, next, a, inWorld), 1); // a car keeps its id while it is sent
    CHECK_EQ(next, 3);
    // put away and used again by the game for a car elsewhere: a new id, so the other game builds a new car
    // (out of view) instead of moving the old copy across the map
    CHECK(ReleaseOwnedId(s, 3, a));
    CHECK(!ReleaseOwnedId(s, 3, a));                 // (already given up: counted once)
    CHECK_EQ(OwnedIdFor(s, 3, next, b, inWorld), 2); // the others are untouched
    CHECK_EQ(OwnedIdFor(s, 3, next, a, inWorld), 3);
    CHECK_EQ(OwnedIdFor(s, 3, next, c, inWorld), 4);
    CHECK_EQ(OwnedIdFor(s, 3, next, d, inWorld), 0); // full: every slot's car is still in the world
    gone = b;                                        // deleted by the game: its slot goes to the next car
    CHECK_EQ(OwnedIdFor(s, 3, next, d, inWorld), 5);
    CHECK_EQ(OwnedIdFor(s, 3, next, a, inWorld), 3);
    CHECK(!ReleaseOwnedId(s, 3, b));                 // no id of its own any more
    int ids = 0;
    for (auto& x : s) if (x.iv) ++ids;
    CHECK_EQ(ids, 3);
}

TEST(util_traffic_role_prefers_racer_over_traffic) {
    CHECK_EQ(TrafficRoleRank(0), 0);
    CHECK_EQ(TrafficRoleRank(1), 1);
    CHECK_EQ(TrafficRoleRank(2), 2);
    CHECK_EQ(TrafficRoleRank(3), 2);                 // racer+cop flags: still a racer
    CHECK_EQ(PreferTrafficFlags(0, 2), 2);
    CHECK_EQ(PreferTrafficFlags(2, 0), 2);
    CHECK_EQ(PreferTrafficFlags(1, 0), 1);
    CHECK(!TrafficRoleChanged(2, false, 2));
    CHECK(TrafficRoleChanged(0, false, 2));          // traffic became a racer
    CHECK(TrafficRoleChanged(2, false, 0));          // racer became traffic
    CHECK(TrafficRoleChanged(0, true, 2));           // bound traffic must not keep the car as a racer
    CHECK(!TrafficRoleChanged(0, true, 0));          // still traffic, still bound: not a role change

    OwnedCarCand c[4] = {
        { 0xA, 100.f, 0 },   // traffic
        { 0xA, -20000.f, 2 },// same car in the racer list (sorts first)
        { 0xB, 10.f, 1 },
        { 0xB, 11.f, 0 },
    };
    CHECK_EQ(DedupOwnedCars(c, 4), 2);
    CHECK_EQ(c[0].key, (uintptr_t)0xA);
    CHECK_EQ(c[0].flags, (uint16_t)2);
    CHECK(c[0].d < 0.f);                             // kept the more urgent (racer) distance
    CHECK_EQ(c[1].key, (uintptr_t)0xB);
    CHECK_EQ(c[1].flags, (uint16_t)1);

    TrafficEntry e[3]{};
    e[0].id = 7; e[0].flags = 2; e[0].model = 0x11; e[0].pos[0] = 1.f;
    e[1].id = 7; e[1].flags = 0; e[1].model = 0x11; e[1].pos[0] = 99.f;  // same racer, also in traffic
    e[2].id = 8; e[2].flags = 0; e[2].model = 0x22;
    CHECK_EQ(DedupTrafficEntries(e, 3), 2);
    CHECK_EQ(e[0].id, (uint16_t)7);
    CHECK_EQ(e[0].flags, (uint16_t)2);               // racer role kept
    CHECK_NEAR(e[0].pos[0], 1.f, 1e-4);             // racer motion kept (not the traffic copy)
    CHECK_EQ(e[1].id, (uint16_t)8);
}

TEST(util_race_traffic_partner_prefers_same_model) {
    const float at[3] = { 0, 0, 0 };
    TrafficCandidate c[4] = {
        { 0xA, {   5, 0, 0 }, false },   // other model, nearest
        { 0xB, { 300, 0, 0 }, false },   // same model, far
        { 0xB, { 100, 0, 0 }, false },   // same model, nearer
        { 0xB, {   1, 0, 0 }, true  },   // same model, nearest, but taken
    };
    CHECK_EQ(PickTrafficPartner(0xB, at, c, 4, false), 2);
    CHECK_EQ(PickTrafficPartner(0xB, at, c, 4, true), 2);     // same model wins over a nearer other model
    CHECK_EQ(PickTrafficPartner(0xC, at, c, 4, false), -1);   // no such model, any model not allowed
    CHECK_EQ(PickTrafficPartner(0xC, at, c, 4, true), 0);     // nearest of any model
}

TEST(util_race_traffic_partner_edge_cases) {
    const float at[3] = { 10, 0, 10 };
    CHECK_EQ(PickTrafficPartner(1, at, nullptr, 0, true), -1);
    TrafficCandidate all[2] = { { 1, { 0, 0, 0 }, true }, { 2, { 0, 0, 0 }, true } };
    CHECK_EQ(PickTrafficPartner(1, at, all, 2, true), -1);    // everything taken
    const float nan = std::numeric_limits<float>::quiet_NaN();
    TrafficCandidate bad[2] = { { 1, { nan, 0, 0 }, false }, { 1, { 50, 0, 50 }, false } };
    CHECK_EQ(PickTrafficPartner(1, at, bad, 2, true), 1);     // a NaN position is never picked
    // greedy binding with `skip` never gives one car to two host cars
    TrafficCandidate c[3] = { { 7, { 0, 0, 0 }, false }, { 7, { 20, 0, 0 }, false }, { 8, { 40, 0, 0 }, false } };
    bool used[3] = {};
    for (int host = 0; host < 4; ++host) {
        int k = PickTrafficPartner(7, at, c, 3, true);
        if (host < 3) { REQUIRE(k >= 0); CHECK(!used[k]); used[k] = true; c[k].skip = true; }
        else CHECK_EQ(k, -1);
    }
    CHECK(used[2]);                                           // the third host car got the other model
}

// ---- smooth traffic handover ----
static CamView Cam(float x, float y, float z, float dx, float dy, float dz, bool valid = true) {
    CamView c{ { x, y, z }, { dx, dy, dz }, valid };
    return c;
}

TEST(util_handover_camera_cone) {
    CamView c = Cam(0, 0, 0, 0, 0, 1);                       // looking along +z (y is up)
    const float ahead[3] = { 0, 0, 50 }, behind[3] = { 0, 0, -50 }, side[3] = { 50, 0, 0 };
    const float ahead45[3] = { 40, 0, 40 }, back80[3] = { 50, 0, -9 }, farAhead[3] = { 0, 0, 400 };
    CHECK(InCameraView(c, ahead, HANDOVER_FAR_M));
    CHECK(InCameraView(c, ahead45, HANDOVER_FAR_M));          // inside the 70 degree half-cone
    CHECK(!InCameraView(c, behind, HANDOVER_FAR_M));
    CHECK(!InCameraView(c, side, HANDOVER_FAR_M));            // 90 degrees off: out of view
    CHECK(!InCameraView(c, back80, HANDOVER_FAR_M));
    CHECK(!InCameraView(c, farAhead, HANDOVER_FAR_M));        // straight ahead but beyond the far limit
    // a car at the cone's edge still shows half of itself: its size widens the cone
    const float edge[3] = { 10.f * sinf(71.f * 3.14159f / 180.f), 0, 10.f * cosf(71.f * 3.14159f / 180.f) };
    CHECK(InCameraView(c, edge, HANDOVER_FAR_M));
    const float edgeFar[3] = { 150.f * sinf(75.f * 3.14159f / 180.f), 0, 150.f * cosf(75.f * 3.14159f / 180.f) };
    CHECK(!InCameraView(c, edgeFar, HANDOVER_FAR_M));
    // a camera direction that isn't unit length works the same
    CamView c2 = Cam(0, 0, 0, 0, 0, 7);
    CHECK(InCameraView(c2, ahead, HANDOVER_FAR_M));
    CHECK(!InCameraView(c2, behind, HANDOVER_FAR_M));
    // right at the camera: seen
    const float here[3] = { 1, 0, -1 };
    CHECK(InCameraView(c, here, HANDOVER_FAR_M));
}

TEST(util_handover_camera_unknown_or_broken) {
    const float behind[3] = { 0, 0, -50 }, farBehind[3] = { 0, 0, -300 };
    CamView none = Cam(0, 0, 0, 0, 0, 1, false);              // unknown camera: everything near counts as seen
    CHECK(InCameraView(none, behind, HANDOVER_FAR_M));
    CHECK(!InCameraView(none, farBehind, HANDOVER_FAR_M));
    CamView zeroDir = Cam(0, 0, 0, 0, 0, 0);
    CHECK(InCameraView(zeroDir, behind, HANDOVER_FAR_M));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float bad[3] = { nan, 0, 0 };
    CHECK(InCameraView(Cam(0, 0, 0, 0, 0, 1), bad, HANDOVER_FAR_M));   // NaN position: assume seen
    CamView nanDir = Cam(0, 0, 0, nan, 0, 1);
    CHECK(InCameraView(nanDir, behind, HANDOVER_FAR_M));
}

TEST(util_handover_may_spawn_unseen) {
    CamView c = Cam(0, 2, -5, 0, 0, 1);                       // chase camera 5 m behind the player
    const float player[3] = { 0, 0, 0 };
    const float behind60[3] = { 0, 0, -60 }, behind20[3] = { 0, 0, -20 }, ahead60[3] = { 0, 0, 60 };
    const float ahead250[3] = { 0, 0, 250 }, side40[3] = { 40, 0, 0 };
    CHECK(MaySpawnUnseen(c, behind60, player));               // behind, not too close
    CHECK(!MaySpawnUnseen(c, behind20, player));              // behind but too close (look-back / mirror)
    CHECK(!MaySpawnUnseen(c, ahead60, player));               // right in front: wait
    CHECK(MaySpawnUnseen(c, ahead250, player));               // in front but far away
    CHECK(MaySpawnUnseen(c, side40, player));                 // beside the player, out of the cone
    CHECK(MaySpawnUnseen(c, behind60, nullptr));
    // unknown camera: only far from the player
    CamView none = Cam(0, 0, 0, 0, 0, 0, false);
    CHECK(!MaySpawnUnseen(none, behind60, player));
    CHECK(MaySpawnUnseen(none, ahead250, player));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float bad[3] = { nan, nan, nan };
    CHECK(!MaySpawnUnseen(c, bad, player));
}

TEST(util_handover_own_car_may_go) {
    CHECK(!OwnCarMayGo(0.5f, 0.f, 50.f));                     // on screen: never
    CHECK(!OwnCarMayGo(0.01f, 0.f, 300.f));
    CHECK(OwnCarMayGo(0.f, 2.f, 20.f));                       // off screen for a while
    CHECK(!OwnCarMayGo(0.f, 0.1f, 20.f));                     // just left the view: wait a moment
    CHECK(OwnCarMayGo(0.f, 0.f, 20.f));                       // not drawn at all
    CHECK(OwnCarMayGo(3.f, 0.f, 600.f));                      // far beyond drawing range
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!OwnCarMayGo(nan, 5.f, 20.f));                      // garbage timer: keep
}

TEST(util_evict_guard_front_rear_and_both_players) {
    PlayerView a{}; a.valid = true;
    a.pos[0] = 0; a.pos[1] = 0; a.pos[2] = 0;
    a.dir[0] = 0; a.dir[1] = 0; a.dir[2] = 1;                  // facing +Z
    auto at = [](float x, float z) { static float p[3]; p[0] = x; p[1] = 0; p[2] = z; return p; };

    // close: any direction, including beside
    CHECK(CarVisibleToPlayer(a, at(0, 20)));
    CHECK(CarVisibleToPlayer(a, at(30, 0)));
    CHECK(CarVisibleToPlayer(a, at(0, -20)));

    // front cone, farther than the close sphere
    CHECK(CarVisibleToPlayer(a, at(0, 120)));
    CHECK(!CarVisibleToPlayer(a, at(0, 200)));                 // beyond front far
    CHECK(!CarVisibleToPlayer(a, at(150, 120)));               // off to the side, out of the cone

    // rear cone (mirrors / look-back), shorter than the front
    CHECK(CarVisibleToPlayer(a, at(0, -60)));
    CHECK(!CarVisibleToPlayer(a, at(0, -100)));                // beyond rear far
    CHECK(InHeadingCone(a.pos, a.dir, at(0, 80), EVICT_FRONT_FAR_M, EVICT_FRONT_COS));
    float back[3] = { -a.dir[0], -a.dir[1], -a.dir[2] };
    CHECK(InHeadingCone(a.pos, back, at(0, -50), EVICT_REAR_FAR_M, EVICT_REAR_COS));

    // the other player: a car in THEIR front, behind us, is still protected
    PlayerView b{}; b.valid = true;
    b.pos[0] = 0; b.pos[1] = 0; b.pos[2] = 400;
    b.dir[0] = 0; b.dir[1] = 0; b.dir[2] = -1;                 // facing us, -Z
    float aheadOfB[3] = { 0, 0, 320 };                         // 80 m in front of B, far from A
    PlayerView views[2] = { a, b };
    CHECK(CarProtectedFromEvict(views, 2, aheadOfB));
    CHECK(!CarVisibleToPlayer(a, aheadOfB));
    CHECK(CarVisibleToPlayer(b, aheadOfB));
    float farAway[3] = { 0, 0, 800 };
    CHECK(!CarProtectedFromEvict(views, 2, farAway));
    PlayerView none{}; none.valid = false;
    CHECK(!CarVisibleToPlayer(none, at(0, 10)));
    CHECK(!CarProtectedFromEvict(nullptr, 0, at(0, 10)));
}

TEST(util_handover_takeover_partner) {
    const float at[3] = { 0, 0, 0 };
    TrafficCandidate c[4] = {
        { 0xA, {   5, 0, 0 }, false },   // other model, near
        { 0xB, {  25, 0, 0 }, false },   // same model, within the same-model range
        { 0xB, {  60, 0, 0 }, false },   // same model, too far to jump in view
        { 0xA, {  15, 0, 0 }, false },   // other model, beyond the any-model range
    };
    CHECK_EQ(PickTakeoverPartner(0xB, at, c, 4, 30.f, 10.f), 1);   // same model first
    CHECK_EQ(PickTakeoverPartner(0xC, at, c, 4, 30.f, 10.f), 0);   // else any model, only close
    c[0].skip = true;
    CHECK_EQ(PickTakeoverPartner(0xC, at, c, 4, 30.f, 10.f), -1);  // nothing close enough
    c[1].skip = true;
    CHECK_EQ(PickTakeoverPartner(0xB, at, c, 4, 30.f, 10.f), -1);  // the far one is never taken
    CHECK_EQ(PickTakeoverPartner(0xB, at, nullptr, 0, 30.f, 10.f), -1);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    TrafficCandidate bad[1] = { { 0xB, { nan, 0, 0 }, false } };
    CHECK_EQ(PickTakeoverPartner(0xB, at, bad, 1, 30.f, 10.f), -1);
}

// ---- no new cars in front of the other player ----
TEST(util_nospawn_in_front_of_the_other_player) {
    const float car[3] = { 100, 5, 200 };
    const float fwd[3] = { 0, 0, 1 };                          // facing +z (y is up)
    auto at = [&](float dx, float dz, float* o) { o[0] = car[0] + dx; o[1] = car[1]; o[2] = car[2] + dz; return o; };
    float p[3];
    CHECK(SpawnSpotBlocked(at(0, 40, p), car, fwd, 1));        // straight ahead, 40 m
    CHECK(SpawnSpotBlocked(at(20, 45, p), car, fwd, 1));       // ahead, a little to the side
    CHECK(SpawnSpotBlocked(at(0, 70, p), car, fwd, 1));        // ahead, 70 m: still in plain view
    CHECK(SpawnSpotBlocked(at(0, 140, p), car, fwd, 1));       // ahead, 140 m
    CHECK(!SpawnSpotBlocked(at(0, 160, p), car, fwd, 1));      // ahead but beyond 150 m
    CHECK(!SpawnSpotBlocked(at(0, -100, p), car, fwd, 1));     // behind, 100 m
    CHECK(!SpawnSpotBlocked(at(0, -40, p), car, fwd, 1));      // behind
    CHECK(!SpawnSpotBlocked(at(45, -10, p), car, fwd, 1));     // beside and a bit behind: out of the cone
    CHECK(SpawnSpotBlocked(at(0, -10, p), car, fwd, 1));       // very close: any direction
    CHECK(SpawnSpotBlocked(at(12, 0, p), car, fwd, 1));
    // the cone starts at the chase camera behind the car: a spot close beside the car counts
    CHECK(SpawnSpotBlocked(at(18, 8, p), car, fwd, 1));
    // height counts in the distance (160 m straight up), not in the cone
    const float above[3] = { car[0], car[1] + 160, car[2] + 10 };
    CHECK(!SpawnSpotBlocked(above, car, fwd, 1));
    const float slope[3] = { car[0], car[1] + 8, car[2] + 30 };
    CHECK(SpawnSpotBlocked(slope, car, fwd, 1));
    // a direction that isn't unit length (a velocity) works the same; two directions: either counts
    const float vel[3] = { 30, 0, 0 };                         // body points +z, sliding along +x
    const float two[6] = { 0, 0, 1, 30, 0, 0 };
    CHECK(SpawnSpotBlocked(at(40, 0, p), car, vel, 1));
    CHECK(SpawnSpotBlocked(at(40, 0, p), car, two, 2));
    CHECK(SpawnSpotBlocked(at(0, 40, p), car, two, 2));
    CHECK(!SpawnSpotBlocked(at(-40, -20, p), car, two, 2));
}

TEST(util_nospawn_unknown_heading_or_bad_input) {
    const float car[3] = { 0, 0, 0 };
    const float behind[3] = { 0, 0, -40 }, farAway[3] = { 0, 0, -80 };
    CHECK(SpawnSpotBlocked(behind, car, nullptr, 0));          // heading unknown: the whole circle
    CHECK(!SpawnSpotBlocked(farAway, car, nullptr, 0));
    const float zero[3] = { 0, 5, 0 };                         // straight up / zero: no usable direction
    CHECK(SpawnSpotBlocked(behind, car, zero, 1));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float nanDir[3] = { nan, 0, nan };
    CHECK(SpawnSpotBlocked(behind, car, nanDir, 1));
    const float bad[3] = { nan, 0, 0 };
    CHECK(!SpawnSpotBlocked(bad, car, nullptr, 0));            // a broken spot is not ours to refuse
    CHECK(!SpawnSpotBlocked(behind, bad, nullptr, 0));
}

TEST(util_nospawn_chasing_cop_copy) {
    // the user's logs (12 Dec): we drive ahead, the other player ~80 m behind; their chasing cops popped up in view
    CamView c = Cam(0, 2, -5, 0, 0, 1);
    const float car[3] = { 0, 0, 0 }, peer[3] = { 0, 0, -80 }, peerAhead[3] = { 0, 0, 100 };
    const float ahead45[3] = { 0, 0, 45 }, ahead82[3] = { 2, 0, 82 }, ahead20[3] = { 0, 0, 20 }, ahead10[3] = { 0, 0, 10 };
    const float withPeer[3] = { 3, 0, 108 }, ahead160[3] = { 0, 0, 160 }, behind40[3] = { 0, 0, -40 };
    CHECK(!ChasingCopCopyMayAppear(c, ahead45, car, peer));       // in view, away from both: waits (was: popped up)
    CHECK(!ChasingCopCopyMayAppear(c, ahead82, car, peer));
    CHECK(!ChasingCopCopyMayAppear(c, ahead20, car, peer));       // close in front of us: waits too (popped up 16-19 m ahead)
    CHECK(!ChasingCopCopyMayAppear(c, ahead10, car, peer));       // never on top of us
    CHECK(ChasingCopCopyMayAppear(c, withPeer, car, peerAhead));  // next to the other player (in view): comes with them
    CHECK(ChasingCopCopyMayAppear(c, ahead160, car, peer));       // far
    CHECK(ChasingCopCopyMayAppear(c, behind40, car, peer));       // out of view
    CHECK(!ChasingCopCopyMayAppear(c, ahead45, car, nullptr));    // no other player known: the plain rule
}

TEST(util_nospawn_mirror_may_appear) {
    CamView c = Cam(0, 2, -5, 0, 0, 1);                       // chase camera 5 m behind the player
    const float ahead40[3] = { 0, 0, 40 }, ahead90[3] = { 0, 0, 90 }, behind30[3] = { 0, 0, -30 }, side50[3] = { 50, 0, 0 };
    CHECK(!MirrorMayAppear(c, ahead40));                      // in view and close: wait
    CHECK(!MirrorMayAppear(c, ahead90));                      // in view at 90 m: still waits (popped up in plain view)
    const float ahead160[3] = { 0, 0, 160 }, behind13[3] = { 0, 0, -13 }, beside[3] = { 6, 0, -3 };
    CHECK(MirrorMayAppear(c, ahead160));                      // in view but farther than 150 m
    CHECK(!MirrorMayAppear(c, behind13));                     // behind the camera but within 15 m: never on top of us
    CHECK(!MirrorMayAppear(c, beside));
    CHECK(MirrorMayAppear(c, behind30));                      // behind the camera
    CHECK(MirrorMayAppear(c, side50));                        // out of the cone
    CamView none = Cam(0, 0, 0, 0, 0, 0, false);              // unknown camera: only farther than 60 m
    CHECK(!MirrorMayAppear(none, behind30));
    CHECK(MirrorMayAppear(none, ahead90));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float bad[3] = { nan, nan, nan };
    CHECK(!MirrorMayAppear(c, bad));
    // the 15 m measured from the car (5 m ahead of that camera), not from the camera
    const float car[3] = { 0, 0, 0 };
    const float behindCar18[3] = { 0, 0, -18 }, sideBack[3] = { 14, 0, -10 };
    CHECK(!MirrorMayAppear(c, behindCar18));                  // 13 m from the camera
    CHECK(MirrorMayAppear(c, behindCar18, car));              // 18 m from the car
    CHECK(MirrorMayAppear(c, sideBack, car));                 // 17 m from the car, 14.9 from the camera
    CHECK(!MirrorMayAppear(c, behind13, car));                // 13 m from the car: never
    const float carFar[3] = { 1000, 0, 1000 };
    CHECK(MirrorMayAppear(none, behind30, carFar));           // unknown camera: the 60 m circle is around the car
    const float car30[3] = { 0, 0, -10 };
    CHECK(!MirrorMayAppear(none, behind30, car30));           // 20 m from that car: waits
    const float carNan[3] = { nan, 0, 0 };
    CHECK(!MirrorMayAppear(c, behind13, carNan));             // broken car position: measured from the camera
}

// ---- AI catch-up ----
TEST(util_catch_up_follows_the_leader) {
    float out = -1;
    CHECK(CatchUpLeaderPct(40.f, true, 55.f, out));  CHECK_EQ(out, 55.f);   // partner ahead
    CHECK(CatchUpLeaderPct(60.f, true, 55.f, out));  CHECK_EQ(out, 60.f);   // we are ahead
    CHECK(CatchUpLeaderPct(40.f, false, 90.f, out)); CHECK_EQ(out, 40.f);   // partner doesn't count
    CHECK(CatchUpLeaderPct(40.f, true, 140.f, out)); CHECK_EQ(out, 100.f);  // never past the finish
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(CatchUpLeaderPct(40.f, true, nan, out));   CHECK_EQ(out, 40.f);
    CHECK(!CatchUpLeaderPct(-1.f, true, 50.f, out));                        // no racer of ours
    CHECK(!CatchUpLeaderPct(nan, true, 50.f, out));
}

TEST(util_hermite) {
    // endpoints
    CHECK_NEAR(Hermite(3, 7, 9, -2, 0.5f, 0.0f), 3, 1e-5);
    CHECK_NEAR(Hermite(3, 7, 9, -2, 0.5f, 1.0f), 9, 1e-5);
    // constant velocity is reproduced exactly: p(t) = 10 + 20 t over 0.1 s
    for (float u = 0; u <= 1.0f; u += 0.125f)
        CHECK_NEAR(Hermite(10, 20, 12, 20, 0.1f, u), 10 + 2 * u, 1e-4);
    // constant acceleration (v 0 -> 10 over 1 s, 5 m travelled): midpoint is 1.25 m
    CHECK_NEAR(Hermite(0, 0, 5, 10, 1.0f, 0.5f), 1.25, 1e-4);
    // standing still stays still
    CHECK_NEAR(Hermite(4, 0, 4, 0, 0.1f, 0.3f), 4, 1e-5);
    // zero time span: tangents drop out, no NaN
    float z = Hermite(1, 100, 2, 100, 0.0f, 0.5f);
    CHECK_NEAR(z, 1.5, 1e-5);
}

TEST(util_lerp3) {
    float a[3] = { 0, 10, -4 }, b[3] = { 2, 20, 4 }, o[3];
    Lerp3(a, b, 0.25f, o);
    CHECK_NEAR(o[0], 0.5, 1e-6); CHECK_NEAR(o[1], 12.5, 1e-6); CHECK_NEAR(o[2], -2, 1e-6);
    Lerp3(a, b, 0, o); CHECK_NEAR(o[1], 10, 1e-6);
    Lerp3(a, b, 1, o); CHECK_NEAR(o[1], 20, 1e-6);
}

static float QLen(const float* q) { return sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); }

TEST(util_nlerp) {
    const float id[4] = { 0, 0, 0, 1 };
    const float s = 0.70710678f;
    const float z90[4] = { 0, 0, s, s };             // 90 degrees about z
    float o[4];

    NlerpQ(id, z90, 0, o);
    CHECK_NEAR(o[3], 1, 1e-5); CHECK_NEAR(o[2], 0, 1e-5);
    NlerpQ(id, z90, 1, o);
    CHECK_NEAR(o[2], s, 1e-5); CHECK_NEAR(o[3], s, 1e-5);

    // halfway is the 45 degree rotation, and the result is unit length
    NlerpQ(id, z90, 0.5f, o);
    CHECK_NEAR(QLen(o), 1, 1e-5);
    CHECK_NEAR(o[2], sinf(3.14159265f / 8), 1e-4);
    CHECK_NEAR(o[3], cosf(3.14159265f / 8), 1e-4);

    // q and -q are the same rotation: must take the short way, not swing through zero
    const float negZ90[4] = { 0, 0, -s, -s };
    float o2[4];
    NlerpQ(id, negZ90, 0.5f, o2);
    CHECK_NEAR(QLen(o2), 1, 1e-5);
    for (int i = 0; i < 4; ++i) CHECK_NEAR(o2[i], o[i], 1e-5);

    // always unit length for unit inputs
    for (float t = 0; t <= 1.0f; t += 0.1f) { NlerpQ(id, z90, t, o); CHECK_NEAR(QLen(o), 1, 1e-5); }

    // degenerate input (all zeros, e.g. a peer that isn't driving): no NaN, no division by zero
    const float zero[4] = { 0, 0, 0, 0 };
    NlerpQ(zero, zero, 0.5f, o);
    for (int i = 0; i < 4; ++i) CHECK(o[i] == 0.0f);
}

TEST(util_validation_rejects_bad_floats) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    CarState s{};                                    // all zeros: "not driving" - valid
    CHECK(ValidCarState(s));
    s = th::MakeState(1, 12.5f, 3000.0f, 90.0f).s;
    CHECK(ValidCarState(s));

    CarState b = s; b.pos[1] = nan;        CHECK(!ValidCarState(b));
    b = s; b.pos[2] = inf;                 CHECK(!ValidCarState(b));
    b = s; b.pos[0] = -inf;                CHECK(!ValidCarState(b));
    b = s; b.pos[0] = 5.0e6f;              CHECK(!ValidCarState(b));   // outside any game world
    b = s; b.rot[0] = nan;                 CHECK(!ValidCarState(b));
    b = s; b.rot[3] = 50.0f;               CHECK(!ValidCarState(b));   // not a rotation
    b = s; b.linVel[2] = 1.0e30f;          CHECK(!ValidCarState(b));
    b = s; b.angVel[0] = nan;              CHECK(!ValidCarState(b));
    b = s; b.speedMps = inf;               CHECK(!ValidCarState(b));
    b = s; b.simTime = nan;                CHECK(!ValidCarState(b));
    b = s; b.simTime = inf;                CHECK(!ValidCarState(b));
    b = s; b.steer = nan;                  CHECK(!ValidCarState(b));
    b = s; b.steer = 40.0f;                CHECK(!ValidCarState(b));   // not a steering value
    b = s; b.rot[0] = b.rot[1] = b.rot[2] = b.rot[3] = 0; CHECK(!ValidCarState(b));   // a car with no rotation
    b = s; b.racePct = nan;                CHECK(!ValidCarState(b));
    b = s; b.racePct = 1.0e30f;            CHECK(!ValidCarState(b));
    b = s; b.lapPct = -50.0f;              CHECK(!ValidCarState(b));
    b = s; b.laps = -3;                    CHECK(!ValidCarState(b));
    b = s; b.checkpoints = 30000;          CHECK(!ValidCarState(b));
    // pursuit fields
    b = s; b.pursuitFlags = PURSUIT_KNOWN_BITS; b.pursuitBar = 100; b.pursuitBarKind = 2; CHECK(ValidCarState(b));
    b = s; b.pursuitFlags = 32;            CHECK(!ValidCarState(b));   // an unknown bit
    b = s; b.pursuitFlags = 0x80;          CHECK(!ValidCarState(b));   // their safehouse bit: gone too
    b = s; b.pursuitBar = -101;            CHECK(!ValidCarState(b));
    b = s; b.pursuitBarKind = 3;           CHECK(!ValidCarState(b));
    b = s; b.racePct = 100.0f; b.laps = 3; CHECK(ValidCarState(b));    // a finished race

    TrafficEntry e = th::MakeTrafficEntry(1, 100.0f);
    CHECK(ValidTrafficEntry(e));
    TrafficEntry eb = e; eb.pos[0] = nan;  CHECK(!ValidTrafficEntry(eb));
    eb = e; eb.linVel[1] = inf;            CHECK(!ValidTrafficEntry(eb));
    eb = e; eb.rot[2] = nan;               CHECK(!ValidTrafficEntry(eb));
    eb = e; eb.angVel[2] = -1.0e20f;       CHECK(!ValidTrafficEntry(eb));

    // limits are inclusive, signs don't matter
    float v[3] = { -MAX_POS, MAX_POS, 0 };
    CHECK(FiniteWithin(v, 3, MAX_POS));
    v[0] = -MAX_POS * 1.01f;
    CHECK(!FiniteWithin(v, 3, MAX_POS));
}

// ---- race standings: the other player's % moved on to "now" ----
TEST(util_race_pct_extrapolates_at_recent_rate) {
    // 10 % -> 11 % in 200 ms = 0.005 %/ms; 40 ms past the newest sample: + 0.2 %
    CHECK_NEAR(RacePctAt(10.f, 1000.0, 11.f, 1200.0, 1240.0), 11.2, 1e-4);
    // not past the newest sample (or exactly on it): the newest value as it is
    CHECK_NEAR(RacePctAt(10.f, 1000.0, 11.f, 1200.0, 1200.0), 11.0, 1e-5);
    CHECK_NEAR(RacePctAt(10.f, 1000.0, 11.f, 1200.0, 1100.0), 11.0, 1e-5);
    // late packets: at most 250 ms ahead (or what the caller allows)
    CHECK_NEAR(RacePctAt(10.f, 1000.0, 11.f, 1200.0, 5000.0), 11.0 + 0.005 * 250, 1e-4);
    CHECK_NEAR(RacePctAt(10.f, 1000.0, 11.f, 1200.0, 1400.0, 100.0), 11.5, 1e-4);
}

TEST(util_race_pct_never_backwards_or_past_100) {
    CHECK_NEAR(RacePctAt(50.f, 1000.0, 0.f, 1100.0, 1150.0), 0.0, 1e-6);       // restart: % dropped, no negative rate
    CHECK_NEAR(RacePctAt(5.f, 1000.0, 5.f, 1100.0, 1150.0), 5.0, 1e-6);        // standing still
    CHECK_NEAR(RacePctAt(99.9f, 1000.0, 99.99f, 1020.0, 1200.0), 100.0, 1e-6); // capped at the finish
    CHECK_NEAR(RacePctAt(1.f, 1000.0, 90.f, 1100.0, 1150.0), 90.0, 1e-6);      // a jump, not a speed: not extrapolated
    CHECK_NEAR(RacePctAt(1.f, 1000.0, 2.f, 1010.0, 1100.0), 2.0, 1e-6);        // samples too close together
    CHECK_NEAR(RacePctAt(3.f, 1000.0, 3.f, 1000.0, 1100.0), 3.0, 1e-6);        // a single sample
    float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_NEAR(RacePctAt(nan, 1000.0, 4.f, 1100.0, 1150.0), 4.0, 1e-6);
    CHECK_NEAR(RacePctAt(1.f, 1000.0, nan, 1100.0, 1150.0), 0.0, 1e-6);
    CHECK_NEAR(RacePctAt(-5.f, 1000.0, -1.f, 1100.0, 1100.0), 0.0, 1e-6);
}

TEST(util_race_order_switches_within_metres) {
    // A 6 km race: 1 m = 1/60 %. Both drive 50 m/s; the other player is 2 m ahead of us right now, but
    // their newest sample is 80 ms old (half the ping + time since it was sent). Moved on to now, their
    // % is ahead of ours, as it should be.
    const double perM = 100.0 / 6000.0;
    double ourM = 3000.0, theirNowM = 3002.0;
    double theirAtNewest = theirNowM - 50.0 * 0.080, theirAtOlder = theirAtNewest - 50.0 * 0.150;
    float est = RacePctAt((float)(theirAtOlder * perM), 1000.0, (float)(theirAtNewest * perM), 1150.0, 1230.0);
    CHECK(est > (float)(ourM * perM));
    CHECK_NEAR(est / perM, theirNowM, 0.5);
    // without moving it on they would still count 2 m behind us
    CHECK((float)(theirAtNewest * perM) < (float)(ourM * perM));
}

// ---- race start: the client leaves the grid slot both games give their own player ----
TEST(util_start_slot_is_the_hosts) {
    float me[3] = { 100, 5, 200 }, peerSame[3] = { 100.5f, 5, 200.4f }, peerApart[3] = { 110, 5, 200 };
    CHECK(SharingStartSpot(me, 0.f, peerSame, 0.f));
    CHECK(SharingStartSpot(me, 0.9f, peerSame, 0.5f));
    CHECK(!SharingStartSpot(me, 0.f, peerApart, 0.f));
    CHECK(!SharingStartSpot(me, 5.f, peerSame, 0.f));                          // racing
    float nan = std::numeric_limits<float>::quiet_NaN(), bad[3] = { nan, 5, 200 };
    CHECK(!SharingStartSpot(bad, 0.f, peerSame, 0.f));
    // the host's slot wins at once; it is the host's grid both screens show
    CHECK(PickStartSlot(true, true, 0) == StartSlot::Host);
    CHECK(PickStartSlot(true, false, 0) == StartSlot::Host);
    // no word yet: wait a moment (the host reads a free slot only once its intro is over)
    CHECK(PickStartSlot(false, true, 0) == StartSlot::Wait);
    CHECK(PickStartSlot(false, true, kHostSlotWaitMs - 1) == StartSlot::Wait);
    // an older host: the slot of their racer here, as before; without one the display-only fallback
    CHECK(PickStartSlot(false, true, kHostSlotWaitMs) == StartSlot::Own);
    CHECK(PickStartSlot(false, false, kHostSlotWaitMs) == StartSlot::None);
    CHECK(PickStartSlot(true, false, kHostSlotWaitMs * 4) == StartSlot::Host);
}
TEST(util_early_host_slot) {
    using namespace NetUtil;
    CHECK(EarlyHostSlot(true, true, true, 0.f, 6.f));
    CHECK(EarlyHostSlot(true, true, true, 0.9f, 39.f));
    CHECK(!EarlyHostSlot(false, true, true, 0.f, 6.f));     // after a restart: the old rule
    CHECK(!EarlyHostSlot(true, false, true, 0.f, 6.f));     // our intro still plays
    CHECK(!EarlyHostSlot(true, true, false, 0.f, 6.f));     // no word from the host yet
    CHECK(!EarlyHostSlot(true, true, true, 3.f, 6.f));      // moving
    CHECK(!EarlyHostSlot(true, true, true, 0.f, 1.5f));     // already there
    CHECK(!EarlyHostSlot(true, true, true, 0.f, 45.f));     // far away: not the grid
}
TEST(util_take_peer_slot_only_when_sharing_a_slot) {
    float me[3] = { 100, 5, 200 }, peerSame[3] = { 100.5f, 5, 200.4f }, slot[3] = { 104, 5, 196 };
    CHECK(ShouldTakePeerSlot(me, 0.f, peerSame, 0.f, slot));
    CHECK(ShouldTakePeerSlot(me, 0.5f, peerSame, 0.9f, slot));                 // settling on the suspension
    float peerApart[3] = { 110, 5, 200 };
    CHECK(!ShouldTakePeerSlot(me, 0.f, peerApart, 0.f, slot));                 // already on different spots
    CHECK(!ShouldTakePeerSlot(me, 12.f, peerSame, 0.f, slot));                 // racing: never move a driving car
    CHECK(!ShouldTakePeerSlot(me, 0.f, peerSame, 12.f, slot));
    float slotHere[3] = { 100.5f, 5, 200 }, slotFar[3] = { 400, 5, 200 };
    CHECK(!ShouldTakePeerSlot(me, 0.f, peerSame, 0.f, slotHere));              // that slot is ours
    CHECK(!ShouldTakePeerSlot(me, 0.f, peerSame, 0.f, slotFar));               // not a grid slot next to us
    float nan = std::numeric_limits<float>::quiet_NaN();
    float bad[3] = { nan, 5, 200 };
    CHECK(!ShouldTakePeerSlot(me, 0.f, bad, 0.f, slot));
    CHECK(!ShouldTakePeerSlot(me, nan, peerSame, 0.f, slot));
    CHECK(!ShouldTakePeerSlot(me, 0.f, peerSame, 0.f, bad));
}

// ---- truck trailers -----------------------------------------------------------------------------
static MotionKey Key(double t, float x, float vx) {
    MotionKey k{};
    k.t = t; k.pos[0] = x; k.rot[3] = 1.f; k.linVel[0] = vx; k.angVel[1] = 0.5f;
    return k;
}

TEST(util_trailer_motion_ring) {
    MotionKey ring[4]; int n = 0;
    CHECK(PushMotionKey(ring, n, 4, Key(100, 0, 0)));
    CHECK(!PushMotionKey(ring, n, 4, Key(100, 1, 0)));   // duplicate time
    CHECK(!PushMotionKey(ring, n, 4, Key(50, 1, 0)));    // late packet
    CHECK_EQ(n, 1);
    for (int i = 1; i <= 5; ++i) CHECK(PushMotionKey(ring, n, 4, Key(100 + 50.0 * i, (float)i, 0)));
    CHECK_EQ(n, 4);                                       // full: the oldest went
    CHECK_NEAR(ring[0].t, 200, 1e-9);
    CHECK_NEAR(ring[3].t, 350, 1e-9);
    int bogus = 99;                                       // a broken count is reset, not used as an index
    CHECK(PushMotionKey(ring, bogus, 4, Key(1, 0, 0)));
    CHECK_EQ(bogus, 1);
}

TEST(util_trailer_sample_motion) {
    float p[3], q[4], v[3], w[3];
    CHECK(!SampleMotion(nullptr, 0, 0, p, q, v, w));
    MotionKey k[2] = { Key(1000, 0, 10), Key(1100, 1, 10) };   // 10 m/s, 1 m in 100 ms
    CHECK(SampleMotion(k, 2, 1050, p, q, v, w));
    CHECK_NEAR(p[0], 0.5, 1e-4);                          // halfway (Hermite with matching velocities = linear)
    CHECK_NEAR(v[0], 10, 1e-4);
    CHECK_NEAR(w[1], 0.5, 1e-5);
    CHECK_NEAR(q[3], 1, 1e-5);
    CHECK(SampleMotion(k, 2, 1150, p, q, v, w));          // 50 ms past the newest: moved on
    CHECK_NEAR(p[0], 1.5, 1e-4);
    CHECK_NEAR(v[0], 10, 1e-4);
    CHECK(SampleMotion(k, 2, 2000, p, q, v, w));          // long past: at most 250 ms on, then held still
    CHECK_NEAR(p[0], 3.5, 1e-4);
    CHECK_NEAR(v[0], 0, 1e-6);
    CHECK_NEAR(w[1], 0, 1e-6);
    CHECK(SampleMotion(k, 2, 500, p, q, v, w));           // before the history: the newest, not moved
    CHECK_NEAR(p[0], 1, 1e-4);
}

TEST(util_trailer_freshness_and_lost) {
    CHECK(!TrailerDataFresh(0, 0, 0));                    // no keys at all
    CHECK(TrailerDataFresh(2, 5000, 5000));
    CHECK(TrailerDataFresh(2, 4000, 5000));
    CHECK(!TrailerDataFresh(2, 3900, 5000));              // the host stopped sending this trailer
    float truck[3] = { 0, 0, 0 }, near_[3] = { 8, 0.5f, 3 }, far_[3] = { 20, 0, 0 };
    float nan_[3] = { std::numeric_limits<float>::quiet_NaN(), 0, 0 };
    CHECK(!TrailerLost(truck, near_));
    CHECK(TrailerLost(truck, far_));
    CHECK(TrailerLost(truck, nan_));
}

TEST(util_trailer_partner_match) {
    CHECK(TrailerMatches(-1, true) && TrailerMatches(-1, false));
    CHECK(TrailerMatches(1, true) && !TrailerMatches(1, false));
    CHECK(TrailerMatches(0, false) && !TrailerMatches(0, true));
    float at[3] = { 0, 0, 0 };
    TrafficCandidate c[3] = { { 0xA, { 2, 0, 0 }, false, true }, { 0xA, { 5, 0, 0 }, false }, { 0xB, { 1, 0, 0 }, false, true } };
    CHECK_EQ(PickTrafficPartner(0xA, at, c, 3, false), 0);         // not known: the nearest of the model
    CHECK_EQ(PickTrafficPartner(0xA, at, c, 3, false, 0), 1);      // a car without a trailer for one without
    CHECK_EQ(PickTrafficPartner(0xA, at, c, 3, false, 1), 0);
    CHECK_EQ(PickTrafficPartner(0xC, at, c, 3, true, 0), 1);       // any model, still without a trailer
    CHECK_EQ(PickTakeoverPartner(0xA, at, c, 3, 30.f, 10.f, 1), 0);
    CHECK_EQ(PickTakeoverPartner(0xC, at, c, 3, 30.f, 10.f, 1), 2); // any model: the nearest truck
    CHECK_EQ(PickTakeoverPartner(0xC, at, c, 3, 30.f, 10.f, 0), 1);
    TrafficCandidate none[1] = { { 0xA, { 1, 0, 0 }, false } };
    CHECK_EQ(PickTakeoverPartner(0xA, at, none, 1, 30.f, 30.f, 1), -1);  // a truck is never shown by a car without its trailer
}

TEST(util_trailer_entry_validation) {
    TrailerEntry e{};
    e.rot[3] = 1.f; e.flags = TRAILER_HITCHED | TRAILER_EMULATED;
    CHECK(ValidTrailerEntry(e));
    TrailerEntry b = e; b.flags = 4; CHECK(!ValidTrailerEntry(b));
    b = e; b.rot[3] = 0; CHECK(!ValidTrailerEntry(b));
    b = e; b.linVel[2] = 2e4f; CHECK(!ValidTrailerEntry(b));
    b = e; b.pos[1] = std::numeric_limits<float>::infinity(); CHECK(!ValidTrailerEntry(b));
}

// ---- collision impulse (src/hitutil.h) -----------------------------------------------------------
TEST(util_hit_apply_uses_extrapolated_pose_and_local_contact) {
    const float here[3] = { 0, 0, 0 };
    // 15 m back: the old 10 m current-ghost gate dropped this. 40 m window accepts it even without extrap.
    const float late[3] = { 0, 0, -15 };
    const float still[3] = { 0, 0, 0 };
    CHECK(HitUtil::ShouldApplyPeerHit(true, false, false, late, still, 0.f, here));
    // 60 m back, no motion, no contact: too far
    const float farAway[3] = { 0, 0, -60 };
    CHECK(!HitUtil::ShouldApplyPeerHit(true, false, false, farAway, still, 0.2f, here));
    // same 60 m, but they were driving towards us at 80 m/s for 0.4 s -> ~28 m, inside the window
    const float towards[3] = { 0, 0, 80 };
    CHECK(HitUtil::ShouldApplyPeerHit(true, false, false, farAway, towards, 0.4f, here));
    // stale packet (older than 1 s), no contact: ignore, even if the last pose was close
    CHECK(!HitUtil::ShouldApplyPeerHit(true, false, false, late, still, 1.5f, here));
    // local contact a moment ago: apply even if the ghost has lagged far away
    CHECK(HitUtil::ShouldApplyPeerHit(true, false, true, farAway, still, 0.2f, here));
    CHECK(!HitUtil::ShouldApplyPeerHit(false, false, true, late, still, 0.f, here));   // not in world
    CHECK(!HitUtil::ShouldApplyPeerHit(true, true, true, late, still, 0.f, here));     // protect / teleport
    const float nanPos[3] = { std::numeric_limits<float>::quiet_NaN(), 0, 0 };
    CHECK(!HitUtil::ShouldApplyPeerHit(true, false, false, nanPos, still, 0.f, here));
    CHECK(!HitUtil::ShouldApplyPeerHit(true, false, false, late, still, 0.f, nullptr));
}

TEST(util_hit_push_scale_and_sustain) {
    CHECK_NEAR(HitUtil::HitPushScale(10.f), 0.6f, 1e-4);
    CHECK_NEAR(HitUtil::HitPushScale(90.f), 0.6f * 45.f / 90.f, 1e-4);   // capped
    CHECK_EQ(HitUtil::HitPushScale(0.f), 0.f);
    CHECK_EQ(HitUtil::HitPushScale(-3.f), 0.f);
    const float push[3] = { 20, 0, 0 };   // 20 m/s along +X
    const float stopped[3] = { 0, 0, 0 };
    float out[3] = {};
    CHECK(HitUtil::SustainPush(stopped, push, 0, 400, out));             // just applied
    CHECK_NEAR(out[0], 20.f, 1e-3);
    CHECK(HitUtil::SustainPush(stopped, push, 200, 400, out));            // half faded: want 10
    CHECK_NEAR(out[0], 10.f, 1e-3);
    CHECK(!HitUtil::SustainPush(stopped, push, 400, 400, out));           // done
    const float already[3] = { 25, 0, 0 };                               // already faster than the push
    CHECK(!HitUtil::SustainPush(already, push, 0, 400, out));
    const float against[3] = { -5, 0, 1 };
    CHECK(HitUtil::SustainPush(against, push, 0, 400, out));
    CHECK(out[0] > against[0]);                                          // pulled towards the push
    CHECK_NEAR(out[1], 0.f, 1e-4);
    CHECK_NEAR(out[2], 1.f, 1e-4);                                       // Y/Z other axis kept (Y is unused, Z kept)
}

TEST(util_hit_side_shove_limited) {
    const float east[3] = { 30, 0, 0 }, eastB[3] = { 28, 0, 3 };          // side by side, ~6 degrees apart
    const float me[3] = { 100, 0, 50 }, beside[3] = { 101, 0, 52.4f };   // 1 m ahead, 2.4 m to the side
    float push[3] = { 1, 0, 12 };                                         // 12 m/s sideways, 1 along
    CHECK(HitUtil::LimitSideShove(push, east, eastB, me, beside));
    CHECK_NEAR(push[0], 1.f, 1e-4);                                       // along the way: kept
    CHECK_NEAR(push[2], HitUtil::SIDE_SHOVE_CAP_MPS, 1e-4);              // sideways: cut to the cap
    float left[3] = { 0, 0, -9 };
    CHECK(HitUtil::LimitSideShove(left, east, eastB, me, beside));
    CHECK_NEAR(left[2], -HitUtil::SIDE_SHOVE_CAP_MPS, 1e-4);             // the other side too
    float small[3] = { 0, 0, 1.5f };
    CHECK(!HitUtil::LimitSideShove(small, east, eastB, me, beside));                  // under the cap: untouched
    CHECK_NEAR(small[2], 1.5f, 1e-6);
    const float north[3] = { 0, 0, 30 };                                  // a T-bone: crossing ways
    float t[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(t, east, north, me, beside));
    CHECK_NEAR(t[2], 12.f, 1e-6);
    const float west[3] = { -30, 0, 0 };                                  // head-on
    float h[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(h, east, west, me, beside));
    const float slow[3] = { 3, 0, 0 };                                    // standing / crawling: a normal push
    float s[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(s, east, slow, me, beside));
    CHECK(!HitUtil::LimitSideShove(s, slow, east, me, beside));
    float rear[3] = { 15, 0, 0 };                                         // a hit from behind: all along the way
    CHECK(!HitUtil::LimitSideShove(rear, east, eastB, me, beside));
    CHECK_NEAR(rear[0], 15.f, 1e-6);
    const float bad[3] = { std::numeric_limits<float>::quiet_NaN(), 0, 0 };
    float b[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(b, bad, east, me, beside));
    const float behind[3] = { 104.5f, 0, 51 };                            // their rear quarter, 4.5 m ahead: a real shove
    float pit[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(pit, east, eastB, me, behind));
    CHECK_NEAR(pit[2], 12.f, 1e-6);
    float nopos[3] = { 0, 0, 12 };
    CHECK(!HitUtil::LimitSideShove(nopos, east, eastB, nullptr, beside));
    CHECK(!HitUtil::LimitSideShove(nullptr, east, eastB, me, beside));
}

TEST(util_obb_overlap_aabb_and_clearance_scale) {
    CHECK_NEAR(HitUtil::COLLIDE_EXTENT_SCALE, 1.25f, 1e-6);
    const float ident[4] = { 0, 0, 0, 1 };
    const float half[3] = { 1.f, 0.5f, 2.f };
    const float origin[3] = { 0, 0, 0 };
    HitUtil::Obb a, b;
    HitUtil::ObbFromPose(origin, ident, half, a);

    // same pose: overlap both with and without the 25% scale
    HitUtil::ObbFromPose(origin, ident, half, b);
    CHECK(HitUtil::ObbsOverlap(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b));

    // centres 2.0 m apart on X, half-width 1: faces touch -> overlap
    const float touch[3] = { 2.f, 0, 0 };
    HitUtil::ObbFromPose(touch, ident, half, b);
    CHECK(HitUtil::ObbsOverlap(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b));

    // 2.4 m: unscaled gap is 0.4 m, no overlap; scaled half is 1.25, 2.4 < 2.5, still overlap
    const float mid[3] = { 2.4f, 0, 0 };
    HitUtil::ObbFromPose(mid, ident, half, b);
    CHECK(!HitUtil::ObbsOverlap(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b, HitUtil::COLLIDE_EXTENT_SCALE));

    // 2.6 m: 2.6 > 2.5, clear even with the 25% scale
    const float clearX[3] = { 2.6f, 0, 0 };
    HitUtil::ObbFromPose(clearX, ident, half, b);
    CHECK(!HitUtil::ObbsOverlap(a, b));
    CHECK(!HitUtil::ObbsOverlapWithClearance(a, b));

    // along Z (length 2+2): 4.4 m is a 0.4 m gap unscaled, overlap only with scale
    const float zmid[3] = { 0, 0, 4.4f };
    HitUtil::ObbFromPose(zmid, ident, half, b);
    CHECK(!HitUtil::ObbsOverlap(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b));
    const float zfar[3] = { 0, 0, 5.1f };
    HitUtil::ObbFromPose(zfar, ident, half, b);
    CHECK(!HitUtil::ObbsOverlapWithClearance(a, b));
}

TEST(util_obb_overlap_rotated) {
    const float ident[4] = { 0, 0, 0, 1 };
    const float yaw90[4] = { 0, 0.70710678f, 0, 0.70710678f };  // 90 deg about Y
    const float half[3] = { 1.f, 0.5f, 2.f };                   // width 2, length 4
    const float origin[3] = { 0, 0, 0 };
    HitUtil::Obb a, b;
    HitUtil::ObbFromPose(origin, ident, half, a);

    // B rotated 90 deg: its length lies on X. Centres 3.1 m apart:
    // unscaled radii 1+2=3, gap 0.1, no overlap; scaled 1.25+2.5=3.75, overlap.
    const float px[3] = { 3.1f, 0, 0 };
    HitUtil::ObbFromPose(px, yaw90, half, b);
    CHECK(!HitUtil::ObbsOverlap(a, b));
    CHECK(HitUtil::ObbsOverlapWithClearance(a, b));

    const float pxFar[3] = { 3.9f, 0, 0 };                      // 3.9 > 3.75
    HitUtil::ObbFromPose(pxFar, yaw90, half, b);
    CHECK(!HitUtil::ObbsOverlapWithClearance(a, b));

    // a broken quat is treated as identity (same as an aligned box at that pose)
    const float bad[4] = { 0, 0, 0, 0 };
    const float beside[3] = { 5.f, 0, 0 };
    HitUtil::Obb c, d;
    HitUtil::ObbFromPose(origin, bad, half, c);
    HitUtil::ObbFromPose(beside, ident, half, d);
    CHECK(!HitUtil::ObbsOverlap(c, d));
}

TEST(util_obb_valid_half_extents) {
    const float ok[3] = { 1.05f, 0.7f, 2.2f };
    CHECK(HitUtil::ValidHalfExtents(ok));
    CHECK(HitUtil::ValidHalfExtents(HitUtil::kDefaultHalfExtent));
    const float tiny[3] = { 0.01f, 0.7f, 2.2f };
    CHECK(!HitUtil::ValidHalfExtents(tiny));
    const float huge[3] = { 1.f, 0.7f, 40.f };
    CHECK(!HitUtil::ValidHalfExtents(huge));
    const float nanv[3] = { 1.f, 0.7f, std::numeric_limits<float>::quiet_NaN() };
    CHECK(!HitUtil::ValidHalfExtents(nanv));
    CHECK(!HitUtil::ValidHalfExtents(nullptr));
}

TEST(util_collide_gate_and_hitch) {
    CHECK(!HitUtil::StateHitch(true, 0));
    CHECK(!HitUtil::StateHitch(true, HitUtil::STATE_HITCH_MS - 1));
    CHECK(HitUtil::StateHitch(true, HitUtil::STATE_HITCH_MS));
    CHECK(HitUtil::StateHitch(true, 1000));
    CHECK(!HitUtil::StateHitch(true, 300, HitUtil::STATE_HITCH_RELAYED_MS)); CHECK(HitUtil::StateHitch(true, HitUtil::STATE_HITCH_RELAYED_MS, HitUtil::STATE_HITCH_RELAYED_MS));
    CHECK(HitUtil::STATE_HITCH_RELAYED_MS > HitUtil::STATE_HITCH_MS);
    CHECK(HitUtil::HitchMsFor(false) == 200); CHECK(HitUtil::HitchMsFor(true) == 400);
    CHECK(HitUtil::StateHitch(false, 0));
    CHECK(HitUtil::StateHitch(false, 10));

    // collisions off (after a start, teleport or hitch)
    CHECK(HitUtil::WantPlayerCollide(true, false, false, false, false));   // boxes clear: back on
    CHECK(!HitUtil::WantPlayerCollide(false, false, false, false, false)); // setting off
    CHECK(!HitUtil::WantPlayerCollide(true, true, false, false, false));   // hitch: off, even if boxes are clear
    CHECK(!HitUtil::WantPlayerCollide(true, false, true, false, false));   // teleport / start hold
    CHECK(!HitUtil::WantPlayerCollide(true, false, false, true, false));   // still overlapping: stay off
    CHECK(!HitUtil::WantPlayerCollide(true, true, true, true, false));
    // collisions on: the cars getting close (about to touch) keeps them on
    CHECK(HitUtil::WantPlayerCollide(true, false, false, true, true));
    CHECK(HitUtil::WantPlayerCollide(true, false, false, false, true));
    CHECK(!HitUtil::WantPlayerCollide(true, true, false, true, true));     // a hitch still turns them off
    CHECK(!HitUtil::WantPlayerCollide(true, false, true, false, true));    // so does a teleport
    CHECK(!HitUtil::WantPlayerCollide(false, false, false, false, true));
}

TEST(util_mirror_take_local_on_approach) {
    using namespace HitUtil;
    float me[3] = { 0, 0, 0 }, still[3] = { 0, 0, 0 };
    float fast[3] = { 0, 0, 40 };                       // 144 km/h along +z
    float ahead[3] = { 0, 0, 8 }, aheadFar[3] = { 0, 0, 20 }, nextLane[3] = { 3.5f, 0, 8 }, behind[3] = { 0, 0, -6 };
    CHECK(TakeLocalOnApproach(me, fast, ahead, still));              // a stopped car ahead, contact in 0.1 s
    CHECK(!TakeLocalOnApproach(me, fast, aheadFar, still));          // still far
    CHECK(!TakeLocalOnApproach(me, fast, nextLane, fast));           // same speed in the next lane
    float slowNext[3] = { 0, 0, 10 };
    CHECK(!TakeLocalOnApproach(me, fast, behind, still));            // going away from it
    CHECK(!TakeLocalOnApproach(me, still, ahead, still));            // nobody moves
    float sideCar[3] = { 6, 0, 30 };
    CHECK(!TakeLocalOnApproach(me, fast, sideCar, slowNext));        // passing a slower car 6 m to the side
    float roadblock[3] = { 1.5f, 0, 6 };
    float slow[3] = { 0, 0, 12 };
    CHECK(TakeLocalOnApproach(me, slow, roadblock, still));          // into a roadblock car off center
    float above[3] = { 0, 6, 6 };
    CHECK(!TakeLocalOnApproach(me, fast, above, still));             // a bridge above
    float nan3[3] = { NAN, 0, 0 };
    CHECK(!TakeLocalOnApproach(nan3, fast, ahead, still));
    CHECK(StillTouching(me, ahead) == false);
    float touching[3] = { 0, 0.2f, 4.5f };
    CHECK(StillTouching(me, touching));
}
TEST(util_car_hold_checks) {
    using namespace HitUtil;
    float v0[3] = { 0, 0, 20 }, pass[3] = { 0.5f, 0, 19 }, hit[3] = { 3, 0, 12 };
    CHECK(!CopyWasHit(v0, pass));                    // a close pass: no hold
    CHECK(CopyWasHit(v0, hit));
    float rot[4] = { 0, 0, 0, 1.05f }, vel[3] = { 0, 0, 300 }, av[3] = { 0, 50, 0 };
    CHECK(SaneHold(rot, vel, av));
    CHECK_NEAR(rot[3], 1.f, 1e-5);                   // normalized
    CHECK_NEAR(vel[2], HOLD_MAX_SPEED, 1e-3);
    CHECK_NEAR(av[1], HOLD_MAX_SPIN, 1e-3);
    float bad[4] = { 0, 0, 0, 0.5f }, v[3] = {}, a[3] = {};
    CHECK(!SaneHold(bad, v, a));
    float nanq[4] = { NAN, 0, 0, 1 };
    CHECK(!SaneHold(nanq, v, a));
    CHECK_NEAR(HoldBlendLeft(0), 1.f, 1e-5);
    CHECK_NEAR(HoldBlendLeft(HOLD_BLEND_MS / 2), 0.5f, 1e-5);
    CHECK_NEAR(HoldBlendLeft(HOLD_BLEND_MS), 0.f, 1e-5);
    CHECK(NewerSeq(5, 4)); CHECK(!NewerSeq(4, 4)); CHECK(!NewerSeq(3, 4));
    CHECK(NewerSeq(2, 0xFFFFFFFEu));                 // wraps
}
TEST(util_mirror_hit_keeps_speed) {
    float n[3] = { 0, 0, 1 };                       // the copy straight ahead
    float before[3] = { 0, 0, 30 }, stopped[3] = { 0, 0, 1 }, out[3];
    CHECK(HitUtil::MirrorHitKeepSpeed(before, stopped, n, out));
    CHECK_NEAR(out[2], 30.f * HitUtil::MIRROR_HIT_KEEP_INTO, 1e-4);   // shove it and go on with it, no wall
    CHECK_NEAR(out[0], 0.f, 1e-4);
    float glancing[3] = { 20, 0, 20 }, after[3] = { 2, 0, 2 };
    CHECK(HitUtil::MirrorHitKeepSpeed(glancing, after, n, out));
    CHECK_NEAR(out[0], 20.f, 1e-4);                 // speed along the contact is kept
    CHECK_NEAR(out[2], 10.f, 1e-4);
    float small[3] = { 0, 0, 29 };
    CHECK(!HitUtil::MirrorHitKeepSpeed(before, small, n, out));   // hardly lost anything
    float away[3] = { 0, 0, -10 }, away2[3] = { 0, 0, -1 };
    CHECK(HitUtil::MirrorHitKeepSpeed(away, away2, n, out));       // hit from behind while backing away
    CHECK_NEAR(out[2], -10.f, 1e-4);
    float z[3] = { 0, 0, 0 };
    CHECK(!HitUtil::MirrorHitKeepSpeed(before, stopped, z, out));  // no direction
    float nan = std::numeric_limits<float>::quiet_NaN(), bad[3] = { nan, 0, 0 };
    CHECK(!HitUtil::MirrorHitKeepSpeed(bad, stopped, n, out));
}


// the partner marker: identity view-projection in render space (x = game z, y = -game x, z = game y)
static void MarkerIdentity(float* M) { for (int i = 0; i < 16; ++i) M[i] = (i % 5 == 0) ? 1.f : 0.f; }

TEST(util_marker_projects_on_screen) {
    float M[16]; MarkerIdentity(M);
    // w = 1: game (x, y, z) -> clip (z, -x, y + up)
    const float p[3] = { 0.f, 0.f, 0.f };
    MarkerPlace a = ProjectMarker(M, p, 0.f);
    CHECK(a.onScreen); CHECK_NEAR(a.x, 0.5f, 1e-6f); CHECK_NEAR(a.y, 0.5f, 1e-6f);
    const float q[3] = { -0.5f, 0.f, 0.5f };             // clip (0.5, 0.5): right and up
    MarkerPlace b = ProjectMarker(M, q, 0.f);
    CHECK(b.onScreen); CHECK_NEAR(b.x, 0.75f, 1e-6f); CHECK_NEAR(b.y, 0.25f, 1e-6f);
}

TEST(util_marker_off_screen_and_behind_point_the_right_way) {
    float M[16]; MarkerIdentity(M);
    const float right[3] = { 0.f, 0.f, 3.f };            // clip x 3: off to the right
    MarkerPlace a = ProjectMarker(M, right, 0.f);
    CHECK(!a.onScreen); CHECK(a.dirX > 0.f); CHECK_NEAR(a.dirY, 0.f, 1e-6f);
    M[15] = -1.f;                                         // w < 0: behind the camera
    const float behindLeft[3] = { 0.f, 0.f, -2.f };
    MarkerPlace b = ProjectMarker(M, behindLeft, 0.f);
    CHECK(!b.onScreen); CHECK(b.dirX < 0.f); CHECK(b.dirY > 0.f);   // keeps its side, biased down
    const float straightBehind[3] = { 0.f, 0.f, 0.f };
    MarkerPlace c = ProjectMarker(M, straightBehind, 0.f);
    CHECK(!c.onScreen); CHECK(c.dirY > 0.f);
}

TEST(util_marker_box_and_scale) {
    float cx, cy, fx, fy;
    const float lift = 32.f;                              // half a chevron: its centre over the car
    MarkerPlace mid{ true, 0.5f, 0.5f, 0.f, 0.f };
    CHECK(MarkerOnBox(mid, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(cy, 540.f - lift, 1e-3f); CHECK_NEAR(fy, 1.f, 1e-6f);   // the drawn place: lifted, not clamped
    MarkerPlace low{ true, 0.5f, 1.0f, 0.f, 0.f };         // on screen at the very bottom: kept whole at the edge
    CHECK(MarkerOnBox(low, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(cx, 960.f, 1e-3f); CHECK_NEAR(cy, 0.97f * 1080.f, 1e-2f);
    MarkerPlace down{ false, 0.f, 0.f, 0.f, 1.f };          // just off the bottom: drawn at the same place, no jump
    CHECK(MarkerOnBox(down, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(cx, 960.f, 1e-3f); CHECK_NEAR(cy, 0.97f * 1080.f, 1e-2f);
    MarkerPlace high{ true, 0.5f, 0.04f, 0.f, 0.f };        // lifted above the top edge: kept whole at the edge
    CHECK(MarkerOnBox(high, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(cy, 0.03f * 1080.f, 1e-2f);
    MarkerPlace left{ false, 0.f, 0.f, -1.f, 0.f };
    CHECK(MarkerOnBox(left, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(cx, 0.03f * 1080.f, 1e-2f); CHECK_NEAR(cy, 540.f, 1e-3f); CHECK_NEAR(fx, -1.f, 1e-6f);
    MarkerPlace none{ false, 0.f, 0.f, 0.f, 0.f };
    CHECK(!MarkerOnBox(none, 1920.f, 1080.f, lift, &cx, &cy, &fx, &fy));
    CHECK_NEAR(MarkerScale(10.f), 1.f, 1e-6f);
    CHECK_NEAR(MarkerScale(400.f), 0.7f, 1e-6f);
    CHECK_NEAR(MarkerScale(230.f), 0.85f, 1e-5f);
}

TEST(util_mode_from_fe_bits) {
    using namespace ModeUtil;
    CHECK_EQ((int)FromFeBits(0), (int)ModeNone);                       // main menu
    CHECK_EQ((int)FromFeBits(1), (int)ModeCareer);
    CHECK_EQ((int)FromFeBits(1 | 0x10000), (int)ModeCareer);           // career, in the safehouse
    CHECK_EQ((int)FromFeBits(2), (int)ModeChallenge);
    CHECK_EQ((int)FromFeBits(4), (int)ModeQuickRace);
    CHECK_EQ((int)FromFeBits(0x20), (int)ModeNone);                    // customize only
    CHECK(std::string(Name(ModeQuickRace)) == "Quick Race");
    CHECK(std::string(Name(ModeNone)).empty());
}

TEST(util_mode_notice_tracker) {
    using namespace ModeUtil;
    Tracker t;
    CHECK_EQ((int)t.Update(ModeCareer), (int)ModeNone);                    // first seen in career: no news
    CHECK_EQ((int)t.Update(ModeCareer), (int)ModeNone);
    CHECK_EQ((int)t.Update(ModeNone), (int)ModeNone);                      // main menu: nothing
    CHECK_EQ((int)t.Update(ModeCareer), (int)ModeNone);                    // back to career: no change
    CHECK_EQ((int)t.Update(ModeQuickRace), (int)ModeQuickRace);            // entered Quick Race
    CHECK_EQ((int)t.Update(ModeQuickRace), (int)ModeNone);                 // once
    CHECK_EQ((int)t.Update(ModeChallenge), (int)ModeChallenge);
    CHECK_EQ((int)t.Update(ModeCareer), (int)ModeCareer);
    CHECK_EQ((int)t.Update(7), (int)ModeNone);                         // unknown value ignored
    t.Reset();
    CHECK_EQ((int)t.Update(ModeQuickRace), (int)ModeQuickRace);            // first seen already in Quick Race: news
}

TEST(util_qr_car_pick) {
    using namespace QrCars;
    const uint32_t pool[3] = { 0x11, 0x22, 0x33 };
    CHECK_EQ(PickFor(true, pool, 3, 5), 0u);              // on their car screen: their own pick
    CHECK_EQ(PickFor(false, pool, 3, 0), 0x11u);          // elsewhere: a random stock car of ours
    CHECK_EQ(PickFor(false, pool, 3, 5), 0x33u);
    CHECK_EQ(PickFor(false, pool, 0, 5), 0u);             // no list: their own car
    CHECK_EQ(PickFor(false, nullptr, 3, 5), 0u);
}

TEST(util_qr_car_store) {
    using namespace QrCars;
    Store st;
    uint32_t a[kSlots] = { 0, 0x997, 0, 0, 0, 0, 0, 0 }, none[kSlots] = {}, out[kSlots] = {};
    CHECK(!st.ForSend(7, out));
    st.SetOwn(7, a);
    CHECK(st.ForSend(7, out) && out[1] == 0x997u);        // our quick race: sent with the invitation
    CHECK_EQ(st.ForJoin(7, 1), 0u);                       // our own older start is never what we join with
    st.Received(9, none);                                 // an invitation without picks: nothing kept
    CHECK(!st.ForSend(9, out));
    uint32_t b[kSlots] = { 0, 0, 0x55, 0, 0, 0, 0, 0 };
    st.Received(9, b);
    CHECK_EQ(st.ForJoin(9, 2), 0x55u);                    // joined: the starter's picks (passed on too)
    CHECK_EQ(st.ForJoin(9, 9), 0u);
    CHECK_EQ(st.ForJoin(8, 2), 0u);                       // another event: nothing
    st.Received(9, none);                                 // a later start of that event with everyone's own pick
    CHECK_EQ(st.ForJoin(9, 2), 0u);
    CHECK(OverrideEnds(0x55, 0x55, 0x41555BEB));          // they drive the picked car now: their report counts
    CHECK(!OverrideEnds(0x55, 0x41555BEB, 0x41555BEB));   // their free-roam car still reported: the pick stays
    CHECK(OverrideEnds(0x55, 0x77, 0x41555BEB));          // they reported another car since: their own pick (no such car there)
    CHECK(OverrideEnds(0x55, 0x41555BEB, 0x41555BEB, true));   // in the race: what they report is their race car
    CHECK(!OverrideEnds(0x55, 0, 0, true));               // nothing reported: the pick stays
    CHECK(!OverrideEnds(0, 0));
}

TEST(util_valid_cribstats) {
    CHECK(NetUtil::ValidCribStats(0, 0, 0)); CHECK(NetUtil::ValidCribStats(100, 5000000, 99999999));
    CHECK(!NetUtil::ValidCribStats(-1, 0, 0)); CHECK(!NetUtil::ValidCribStats(101, 0, 0));
    CHECK(!NetUtil::ValidCribStats(50, -1, 0)); CHECK(!NetUtil::ValidCribStats(50, 0, -1));
}
