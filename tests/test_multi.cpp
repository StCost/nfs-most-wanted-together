// More than two players: the host gives clients slots, relays their cars to each other, keeps some
// packets to its primary client, lets the next client take the primary's place, times players out.
#include "net_helpers.h"

using namespace th;

namespace {
    struct Sent { uint32_t ip; uint16_t port; std::vector<uint8_t> d; };
    std::vector<Sent> g_to;
    void CaptureTo(uint32_t ip, uint16_t port, const void* d, int len) {
        const uint8_t* b = (const uint8_t*)d;
        g_to.push_back({ ip, port, std::vector<uint8_t>(b, b + len) });
    }
    constexpr uint32_t IP3 = 0x0A000003, IP4 = 0x0A000004, IP5 = 0x0A000005;
    int CountTo(uint32_t ip, uint8_t type, int from = -1) {
        int n = 0;
        for (auto& s : g_to) {
            if (s.ip != ip || s.d.size() < sizeof(PacketHeader)) continue;
            const PacketHeader* h = (const PacketHeader*)s.d.data();
            if (h->type == type && (from < 0 || h->from == from)) ++n;
        }
        return n;
    }
    const HelloPacket* HelloTo(uint32_t ip) {
        for (auto& s : g_to)
            if (s.ip == ip && s.d.size() >= sizeof(HelloPacket) && ((const PacketHeader*)s.d.data())->type == PKT_HELLO)
                return (const HelloPacket*)s.d.data();
        return nullptr;
    }
    struct Multi : NetFixture {
        explicit Multi(bool host) : NetFixture(host, false) { g_to.clear(); Net::Test_SetCaptureTo(&CaptureTo); }
        ~Multi() { g_to.clear(); }
    };
}

TEST(multi_host_gives_slots) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    CHECK(Net::Stats().connected);
    CHECK_STR(Net::Stats().peerName, "A");
    REQUIRE(HelloTo(PEER_IP) && HelloTo(IP3) && HelloTo(IP4));
    CHECK_EQ(HelloTo(PEER_IP)->slot, 1);
    CHECK_EQ(HelloTo(IP3)->slot, 2);
    CHECK_EQ(HelloTo(IP4)->slot, 3);
    CHECK_EQ(HelloTo(IP3)->maxPlayers, 8);
    CHECK_EQ(Net::PlayerCount(), 4);
    CHECK(Net::ExtraConnected(2) && Net::ExtraConnected(3) && !Net::ExtraConnected(4));
    CHECK(!Net::ExtraConnected(1));           // slot 1 is the partner, not an extra
    CHECK_STR(Net::ExtraName(2), "B");
    CHECK_STR(Net::ExtraName(3), "C");
}

TEST(multi_host_full_at_max_players) {
    Multi f(true);
    g_cfg.maxPlayers = 3;
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    CHECK_EQ(Net::PlayerCount(), 3);
    CHECK(HelloTo(IP4) == nullptr);           // no slot for the fourth
    CHECK(!Net::ExtraConnected(3));
}

TEST(multi_host_relays_states_with_slot) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    g_to.clear();
    Inject(MakeState(5, 1.0f, 10, 0));        // the partner's car goes to B and C as slot 1
    CHECK_EQ(CountTo(IP3, PKT_STATE, 1), 1);
    CHECK_EQ(CountTo(IP4, PKT_STATE, 1), 1);
    CHECK_EQ(CountTo(PEER_IP, PKT_STATE), 0);
    f.Advance(50);
    Inject(MakeState(5, 1.0f, 20, 0), IP3);   // B's car goes to A and C as slot 2
    CHECK_EQ(CountTo(PEER_IP, PKT_STATE, 2), 1);
    CHECK_EQ(CountTo(IP4, PKT_STATE, 2), 1);
    CHECK_EQ(CountTo(IP3, PKT_STATE), 1);     // only the partner's relayed one, never its own
    CHECK(Net::ExtraLatest(2).valid);
    CHECK_NEAR(Net::ExtraLatest(2).s.pos[0], 20.0f, 0.001f);
    CHECK_NEAR(Net::Latest().s.pos[0], 10.0f, 0.001f);   // the partner's own snapshot untouched
}

TEST(multi_host_throttles_relayed_states) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    for (int i = 0; i < 10; ++i) { Inject(MakeState(10 + i, 1.0f + i * 0.01f, (float)i, 0)); f.Advance(10); }
    int n = CountTo(IP3, PKT_STATE, 1);
    CHECK(n >= 3 && n <= 4);                  // 100 ms at one per 30 ms
}

TEST(multi_primary_only_packets) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    TrafficEntry e = MakeTrafficEntry(1, 5);
    Net::SendTraffic(&e, 1, 1.0f);
    CHECK(CountTo(PEER_IP, PKT_TRAFFIC) == 1);
    CHECK(CountTo(IP3, PKT_TRAFFIC) == 0);
    Net::SendTrafficTo(2, &e, 1, 1.0f);
    CHECK(CountTo(IP3, PKT_TRAFFIC) == 1);
    Net::SendTrafficTo(1, &e, 1, 1.0f);       // slot 1 has its own path
    CHECK(CountTo(PEER_IP, PKT_TRAFFIC) == 1);
}

TEST(multi_next_client_takes_primary_place) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    PacketHeader bye = Hdr(PKT_BYE, 9);
    Inject(bye);
    CHECK(!Net::Stats().connected);
    CHECK(CountTo(IP3, PKT_BYE, 1) >= 1);     // the others hear A left
    g_to.clear();
    f.Advance(100);
    Inject(MakeState(20, 2.0f, 30, 0), IP3);  // B talks first: it becomes the partner
    CHECK(Net::Stats().connected);
    CHECK_EQ(Net::Test_GetState().peerIp, IP3);
    CHECK(!Net::ExtraConnected(2));
    CHECK(Net::ExtraConnected(3));
    REQUIRE(HelloTo(IP3) != nullptr);
    CHECK_EQ(HelloTo(IP3)->slot, 1);
    CHECK_EQ(CountTo(IP4, PKT_BYE, 2), 2);    // C drops B's old slot ...
    CHECK_EQ(CountTo(IP4, PKT_STATE, 1), 1);  // ... and sees it as slot 1
    CHECK_EQ(Net::PlayerCount(), 3);
    CHECK(Net::ExtraBecamePrimary(2));        // not a "left" for slot 2
    CHECK(!Net::ExtraBecamePrimary(3));
    f.Advance(2500);
    CHECK(!Net::ExtraBecamePrimary(2));
}

TEST(multi_host_extra_times_out) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    for (int i = 0; i < 34; ++i) {   // A and C keep talking, B goes quiet (15 s)
        f.Advance(500);
        Inject(MakeState(10 + i, 1.0f + i * 0.5f, 0, 0));
        Inject(MakeState(10 + i, 1.0f + i * 0.5f, 0, 0), IP4);
        Net::Tick();
    }
    CHECK(Net::Stats().connected);
    CHECK(!Net::ExtraConnected(2));
    CHECK(Net::ExtraConnected(3));
    CHECK(CountTo(IP4, PKT_BYE, 2) >= 1);
    CHECK(CountTo(PEER_IP, PKT_BYE, 2) >= 1);
}

TEST(multi_bye_of_partner_does_not_mute_others) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    PacketHeader bye = Hdr(PKT_BYE, 9);
    Inject(bye);
    f.Advance(100);
    Inject(MakeState(30, 3.0f, 1, 0), IP3);
    CHECK(Net::Stats().connected);            // B was heard and took the place
}

TEST(multi_client_learns_slot_and_others) {
    Multi f(false);
    HelloPacket h = MakeHello("Host"); h.slot = 3; h.maxPlayers = 6;
    Inject(h);
    CHECK(Net::Stats().connected);
    CHECK_EQ(Net::SelfSlot(), 3);
    CHECK_EQ(Net::MaxPlayers(), 6);
    // the host relays slots 1 and 2
    HelloPacket a = MakeHello("A", 2); a.h.from = 1; Inject(a);
    HelloPacket b = MakeHello("B", 2); b.h.from = 2; Inject(b);
    StatePacket s = MakeState(4, 1.0f, 50, 0); s.h.from = 2; Inject(s);
    CHECK(Net::ExtraConnected(1) && Net::ExtraConnected(2));
    CHECK(!Net::ExtraConnected(3));           // ourselves
    CHECK_STR(Net::ExtraName(1), "A");
    CHECK_NEAR(Net::ExtraLatest(2).s.pos[0], 50.0f, 0.001f);
    CHECK(!Net::Latest().valid);              // the host's snapshot is not touched
    CHECK_EQ(Net::PlayerCount(), 4);
    // our own slot coming back is ignored
    StatePacket me = MakeState(5, 1.0f, 99, 0); me.h.from = 3; Inject(me);
    CHECK(!Net::ExtraConnected(3));
    // a relayed bye drops that player
    PacketHeader bye = Hdr(PKT_BYE, 6, 0, 1); Inject(bye);
    CHECK(!Net::ExtraConnected(1));
    CHECK(Net::Stats().connected);
}

TEST(multi_client_ignores_non_relayed_from_others) {
    Multi f(false);
    Inject(MakeHello("Host"));
    TrafficPacket tr{}; tr.h = Hdr(PKT_TRAFFIC, 3, 0, 2); tr.count = 0;
    InjectRaw(&tr, (int)offsetof(TrafficPacket, e));
    CHECK(!Net::ExtraConnected(2));
}

TEST(multi_client_drops_others_with_host) {
    Multi f(false);
    Inject(MakeHello("Host"));
    HelloPacket a = MakeHello("A", 2); a.h.from = 2; Inject(a);
    CHECK(Net::ExtraConnected(2));
    PacketHeader bye = Hdr(PKT_BYE, 3); Inject(bye);
    Net::Tick();
    CHECK(!Net::ExtraConnected(2));
}

TEST(multi_sample_extra_interpolates) {
    Multi f(false);
    Inject(MakeHello("Host"));
    for (int i = 0; i < 10; ++i) {
        g_clockMs = 1000.0 + i * 33.0;
        StatePacket s = MakeState(10 + i, 1.0f + i * 0.033f, i * 1.0f, 30.0f); s.h.from = 2;
        Inject(s);
    }
    g_clockMs = 1000.0 + 9 * 33.0;
    CarState out{};
    REQUIRE(Net::SampleExtra(2, 100.0, out, nullptr));
    CHECK(out.pos[0] > 4.0f && out.pos[0] < 8.0f);
    CHECK(!Net::SampleExtra(4, 100.0, out, nullptr));
}

TEST(multi_host_sends_events_and_pursuits_to_all) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    Net::SendEvent(0x1234u, "e");               // every player follows the host into its races
    CHECK(CountTo(PEER_IP, PKT_EVENT) >= 1);
    CHECK(CountTo(IP3, PKT_EVENT) >= 1);
    Net::SendRestart(0x1234u, 1);
    CHECK(CountTo(IP3, PKT_RESTART) >= 1);
    int32_t v[PSTATS_COUNT] = {};
    Net::SendPursuitStats(7u, v);               // the whole group shares the pursuit
    CHECK(CountTo(PEER_IP, PKT_PSTATS) >= 1);
    CHECK(CountTo(IP3, PKT_PSTATS) >= 1);
    float dv[3] = { 5.f, 0.f, 0.f };
    Net::SendCarHit(7, dv);                     // hits: the partner's only
    CHECK_EQ(CountTo(IP3, PKT_CARHIT), 0);
    float pos[3] = { 1.f, 2.f, 3.f };
    Net::SendGridSlot(0x1234u, pos, false);     // the partner's grid slot: theirs only
    CHECK_EQ(CountTo(IP3, PKT_GRIDSLOT), 0);
    Net::SendGridSlotTo(2, 0x1234u, pos);       // a 3rd player's: theirs only
    CHECK_EQ(CountTo(IP3, PKT_GRIDSLOT), 1);
    CHECK_EQ(CountTo(PEER_IP, PKT_GRIDSLOT), 1);
}

TEST(multi_host_rebind_same_game) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("A"), IP4);              // A's game from a new address: no new slot
    CHECK_EQ(Net::PlayerCount(), 3);
    CHECK_EQ(Net::Test_GetState().peerIp, IP4);
    Inject(MakeHello("B"), IP5);              // the same for an extra
    CHECK_EQ(Net::PlayerCount(), 3);
    CHECK(Net::ExtraConnected(2));
}

TEST(multi_leaving_extra_not_promoted) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(Hdr(PKT_BYE, 9));                  // A leaves
    Inject(Hdr(PKT_BYE, 9), IP3);             // and B
    f.Advance(100);
    Inject(MakeState(30, 3.0f, 1, 0), IP3);   // B's last state in flight
    CHECK(!Net::Stats().connected);
}

TEST(multi_client_keeps_relayed_player_through_pings) {
    Multi f(false);
    Inject(MakeHello("Host"));
    HelloPacket a = MakeHello("A", 2); a.h.from = 2; Inject(a);
    for (int i = 0; i < 40; ++i) {
        f.Advance(1000);
        PingPacket p{}; p.h = Hdr(PKT_PING, 0, 0, 2); Inject(p);
        PingPacket hp{}; hp.h = Hdr(PKT_PING, 0); Inject(hp);
        Net::Tick();
    }
    CHECK(Net::ExtraConnected(2));
}

namespace {
    int g_hitFromK = -1, g_hitFromN = 0; float g_hitFromDv0 = 0;
    void CaptureHitFrom(int k, const float* dv) { g_hitFromK = k; ++g_hitFromN; g_hitFromDv0 = dv[0]; }
    XHitPacket MakeXHit(uint8_t to, uint32_t hitSeq, uint8_t from = 0) {
        XHitPacket p{}; p.hit.h = Hdr(PKT_XHIT, hitSeq, 0, from); p.hit.hitSeq = hitSeq;
        p.hit.dv[0] = 7.f; p.to = to; return p;
    }
    const XHitPacket* XHitTo(uint32_t ip) {
        for (auto& s : g_to)
            if (s.ip == ip && s.d.size() >= sizeof(XHitPacket) && ((const PacketHeader*)s.d.data())->type == PKT_XHIT)
                return (const XHitPacket*)s.d.data();
        return nullptr;
    }
}

TEST(multi_host_forwards_hits_between_clients) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    g_to.clear();
    Inject(MakeXHit(2, 50));                  // A (slot 1) hit B (slot 2)
    REQUIRE(XHitTo(IP3));
    CHECK_EQ(XHitTo(IP3)->hit.h.from, 1);
    CHECK(!XHitTo(IP4) && !XHitTo(PEER_IP));
    g_to.clear();
    Inject(MakeXHit(1, 51, 5), IP3);          // B hit A; a wrong sender slot is replaced by the real one
    REQUIRE(XHitTo(PEER_IP));
    CHECK_EQ(XHitTo(PEER_IP)->hit.h.from, 2);
    g_to.clear();
    Inject(MakeXHit(2, 52), IP3);             // to itself: dropped
    Inject(MakeXHit(0, 53), IP3);             // to the host: that is a plain hit, dropped here
    Inject(MakeXHit(6, 54), IP3);             // nobody there
    CHECK(g_to.empty());
}

TEST(multi_host_hits_extra_directly) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    float dv[3] = { 3, 0, 1 };
    Net::SendHitTo(2, dv);
    CHECK_EQ(CountTo(IP3, PKT_HIT, 0), 2);
    CHECK_EQ(CountTo(PEER_IP, PKT_HIT), 0);
    g_hitFromN = 0; Net::OnHitFrom = &CaptureHitFrom;
    HitPacket h{}; h.h = Hdr(PKT_HIT, 60); h.hitSeq = 60; h.dv[0] = 2.f;
    Inject(h, IP3); Inject(h, IP3);           // B hit us (we are its partner): two copies, one hit
    CHECK_EQ(g_hitFromN, 1);
    CHECK_EQ(g_hitFromK, 2);
    Net::OnHitFrom = nullptr;
}

TEST(multi_client_gets_hits_from_others) {
    Multi f(false);
    HelloPacket hh = MakeHello("Host"); hh.slot = 3; Inject(hh);
    HelloPacket a = MakeHello("A", 2); a.h.from = 1; Inject(a);
    g_hitFromN = 0; Net::OnHitFrom = &CaptureHitFrom;
    Inject(MakeXHit(3, 70, 1)); Inject(MakeXHit(3, 70, 1));   // two copies of one hit from A
    CHECK_EQ(g_hitFromN, 1);
    CHECK_EQ(g_hitFromK, 1);
    CHECK_NEAR(g_hitFromDv0, 7.f, 0.001f);
    Inject(MakeXHit(2, 71, 1));               // meant for someone else
    Inject(MakeXHit(3, 72, 4));               // from a player we don't know
    CHECK_EQ(g_hitFromN, 1);
    g_to.clear();
    float dv[3] = { 1, 0, 0 };
    Net::SendHitTo(1, dv);                    // ours to A goes through the host
    REQUIRE(XHitTo(PEER_IP));
    CHECK_EQ(XHitTo(PEER_IP)->to, 1);
    Net::OnHitFrom = nullptr;
}

TEST(multi_host_keeps_no_slot_for_a_player_already_back) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);                // slot 2
    HelloPacket b2 = MakeHello("B"); uint32_t id = 12345; memcpy(b2.name + 20, &id, 4);
    Inject(b2, IP4);                            // B's game restarted: a new game, slot 3
    REQUIRE(HelloTo(IP4));
    CHECK_EQ(HelloTo(IP4)->slot, 3);
    for (int i = 0; i < 16; ++i) {              // the old slot 2 times out
        f.Advance(1000);
        PingPacket p{}; p.h = Hdr(PKT_PING, 0); Inject(p); Inject(p, IP4);
        Net::Tick();
    }
    CHECK(!Net::ExtraConnected(2));
    CHECK(Net::ExtraConnected(3));
    g_to.clear();
    Inject(MakeHello("D"), IP5);                // not kept for B, who is in slot 3
    REQUIRE(HelloTo(IP5));
    CHECK_EQ(HelloTo(IP5)->slot, 2);
}

TEST(multi_host_gives_a_returning_player_its_slot) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(Hdr(PKT_BYE, 9), IP3);             // B (slot 2) leaves
    f.Advance(3000);
    g_to.clear();
    Inject(MakeHello("D"), IP4);              // a new player does not take B's slot
    REQUIRE(HelloTo(IP4));
    CHECK_EQ(HelloTo(IP4)->slot, 3);
    g_to.clear();
    Inject(MakeHello("B"), IP5);              // B is back (another port or address)
    REQUIRE(HelloTo(IP5));
    CHECK_EQ(HelloTo(IP5)->slot, 2);
    CHECK_STR(Net::ExtraName(2), "B");
}

namespace {
    int g_carHitN = 0; uint16_t g_carHitId = 0; int g_carHitFrom = -1;
    void CaptureCarHit(uint16_t id, const float*) { ++g_carHitN; g_carHitId = id; g_carHitFrom = Net::PacketFrom(); }
}

TEST(multi_host_forwards_car_hits_to_the_bubble_owner) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    g_to.clear();
    // B (slot 2) hit a car of A's bubble (slot 1)
    uint8_t buf[sizeof(FwdPacket) + sizeof(CarHitPacket)] = {};
    FwdPacket fw{}; fw.h = Hdr(PKT_XFWD, 9); fw.to = 1;
    CarHitPacket ch{}; ch.h = Hdr(PKT_CARHIT, 9); ch.hitSeq = 5; ch.id = 0x8003;
    memcpy(buf, &fw, sizeof(fw)); memcpy(buf + sizeof(fw), &ch, sizeof(ch));
    InjectRaw(buf, (int)sizeof(buf), IP3);
    CHECK_EQ(CountTo(PEER_IP, PKT_CARHIT, 2), 1);
    CHECK_EQ(CountTo(IP4, PKT_CARHIT), 0);
}

TEST(multi_client_car_hits_go_to_the_owner) {
    Multi f(false);
    HelloPacket hh = MakeHello("Host"); hh.slot = 3; Inject(hh);
    HelloPacket a = MakeHello("A", 2); a.h.from = 1; Inject(a);
    float dv[3] = { 1, 0, 0 };
    g_to.clear();
    Net::SendCarHit(5, dv);                   // the host's car: straight to the host
    CHECK_EQ(CountTo(PEER_IP, PKT_CARHIT), 2);
    g_to.clear();
    Net::SendCarHit(0x8005, dv, 1);           // A's bubble car: through the host
    CHECK_EQ(CountTo(PEER_IP, PKT_XFWD), 2);
    CHECK_EQ(CountTo(PEER_IP, PKT_CARHIT), 0);
    g_to.clear();
    Net::SendCarHit(0x8005, dv);              // a client's car with no owner known: nowhere
    CHECK(g_to.empty());
    // A hit one of ours: two copies, one hit; a player we don't know is dropped
    g_carHitN = 0; Net::OnCarHit = &CaptureCarHit;
    CarHitPacket ch{}; ch.h = Hdr(PKT_CARHIT, 30, 0, 1); ch.hitSeq = 30; ch.id = 0x8002;
    Inject(ch); Inject(ch);
    CHECK_EQ(g_carHitN, 1);
    CHECK_EQ(g_carHitFrom, 1);
    CHECK_EQ(g_carHitId, 0x8002);
    ch.h.from = 5; ch.hitSeq = 31; Inject(ch);
    CHECK_EQ(g_carHitN, 1);
    Net::OnCarHit = nullptr;
}

// ---- traffic bubbles ----
namespace { int g_trN = 0, g_trFrom = -1; }

TEST(multi_bubble_host_tracks_capable_clients) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    CHECK(!Net::BubbleCapable(1) && !Net::BubbleCapable(2));
    BubblePacket ack{}; ack.h = Hdr(PKT_BUBBLE, 5);
    Inject(ack); Inject(ack, IP3);
    CHECK(Net::BubbleCapable(1) && Net::BubbleCapable(2));
    g_to.clear();
    Net::SendBubble(2, 1, 0);
    CHECK_EQ(CountTo(IP3, PKT_BUBBLE, 0), 1);
    CHECK_EQ(CountTo(PEER_IP, PKT_BUBBLE), 0);
}

TEST(multi_bubble_host_forwards_traffic_with_sender_slot) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    // B (slot 2) streams its cars to A (slot 1)
    uint8_t buf[sizeof(FwdPacket) + sizeof(TrafficPacket)] = {};
    FwdPacket fw{}; fw.h = Hdr(PKT_XFWD, 9); fw.to = 1;
    TrafficPacket tr{}; tr.h = Hdr(PKT_TRAFFIC, 9); tr.count = 0;
    int n = (int)offsetof(TrafficPacket, e);
    memcpy(buf, &fw, sizeof(fw)); memcpy(buf + sizeof(fw), &tr, n);
    InjectRaw(buf, (int)sizeof(fw) + n, IP3);
    CHECK_EQ(CountTo(PEER_IP, PKT_TRAFFIC, 2), 1);
    // not to the sender itself, not a foreign inner type
    g_to.clear();
    fw.to = 2; memcpy(buf, &fw, sizeof(fw));
    InjectRaw(buf, (int)sizeof(fw) + n, IP3);
    tr.h.type = PKT_HIT; fw.to = 1; memcpy(buf, &fw, sizeof(fw)); memcpy(buf + sizeof(fw), &tr, n);
    InjectRaw(buf, (int)sizeof(fw) + n, IP3);
    CHECK_EQ((int)g_to.size(), 0);
}

TEST(multi_bubble_client_takes_traffic_only_from_its_source) {
    Multi f(false);
    HelloPacket hh = MakeHello("Host"); hh.slot = 3; Inject(hh);
    CHECK_EQ(Net::BubbleSource(), -1);
    g_trN = 0; g_trFrom = -1;
    Net::OnTraffic = [](const TrafficEntry*, int, double) { ++g_trN; g_trFrom = Net::TrafficFrom(); };
    TrafficPacket tr{}; tr.h = Hdr(PKT_TRAFFIC, 20, 0, 2); tr.count = 0;
    int n = (int)offsetof(TrafficPacket, e);
    InjectRaw(&tr, n);                        // no bubble yet: player 2's traffic is dropped
    CHECK_EQ(g_trN, 0);
    BubblePacket b{}; b.h = Hdr(PKT_BUBBLE, 21); b.source = 2; b.members = (1u << 3) | (1u << 1) | 1u;
    Inject(b);
    CHECK_EQ(Net::BubbleSource(), 2);
    CHECK_EQ(Net::BubbleMembers(), 1u << 1);  // without us and the host's bit
    tr.h.seq = 22; InjectRaw(&tr, n);
    CHECK_EQ(g_trN, 1);
    CHECK_EQ(g_trFrom, 2);
    CHECK_EQ(Net::TrafficFrom(), 0);
    tr.h = Hdr(PKT_TRAFFIC, 23, 0, 1); InjectRaw(&tr, n);   // another player's: not ours to show
    CHECK_EQ(g_trN, 1);
    Net::OnTraffic = nullptr;
}

namespace {
    PursuitStatsPacket MakePStats(uint32_t seq, uint8_t from, uint32_t id, int32_t v0) {
        PursuitStatsPacket p{}; p.h = Hdr(PKT_PSTATS, seq, 0, from); p.pursuitId = id; p.v[0] = v0;
        return p;
    }
    MilestonePacket MakeMilestone(uint32_t seq, uint8_t from, uint32_t msgId) {
        MilestonePacket p{}; p.h = Hdr(PKT_MILESTONE, seq, 0, from); p.msgId = msgId; p.key = 42; p.bin = 15;
        return p;
    }
    int g_msCalls = 0, g_msFrom = -1;
    void CountMilestone(uint32_t, uint8_t, uint32_t, uint16_t, float) { ++g_msCalls; g_msFrom = Net::PacketFrom(); }
}

TEST(multi_host_relays_group_packets_from_extra) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    Inject(MakeHello("C"), IP4);
    g_to.clear();
    Inject(MakePStats(5, 0, 9u, 300), IP3);    // B's pursuit stats go to A and C as slot 2
    CHECK_EQ(CountTo(PEER_IP, PKT_PSTATS, 2), 1);
    CHECK_EQ(CountTo(IP4, PKT_PSTATS, 2), 1);
    CHECK_EQ(CountTo(IP3, PKT_PSTATS), 0);
    uint32_t id = 0, cnt = 0; int32_t v[PSTATS_COUNT] = {};
    REQUIRE(Net::PursuitStatsOf(2, id, v, cnt));   // and the host keeps them as B's
    CHECK_EQ(id, 9u); CHECK_EQ(v[0], 300); CHECK_EQ(cnt, 1u);
    CHECK(!Net::PeerPursuitStats(id, v, cnt));     // not the partner's
    CHECK_EQ(cnt, 0u);
    Inject(MakePStats(6, 0, 4u, 70));           // the partner's go to B and C as slot 1
    CHECK_EQ(CountTo(IP3, PKT_PSTATS, 1), 1);
    CHECK_EQ(CountTo(IP4, PKT_PSTATS, 1), 1);
    REQUIRE(Net::PeerPursuitStats(id, v, cnt));
    CHECK_EQ(id, 4u); CHECK_EQ(v[0], 70);
    Inject(MakeMilestone(7, 0, 11u), IP4);      // a milestone of C reaches A and B
    CHECK_EQ(CountTo(PEER_IP, PKT_MILESTONE, 3), 1);
    CHECK_EQ(CountTo(IP3, PKT_MILESTONE, 3), 1);
}

TEST(multi_client_pursuit_stats_by_slot) {
    Multi f(false);
    HelloPacket h = MakeHello("Host"); h.slot = 3; Inject(h);
    Inject(MakePStats(5, 2, 9u, 300));          // another client's, relayed by the host
    Inject(MakePStats(5, 0, 4u, 70));           // the host's own: the same seq is another player's
    uint32_t id = 0, cnt = 0; int32_t v[PSTATS_COUNT] = {};
    REQUIRE(Net::PursuitStatsOf(2, id, v, cnt));
    CHECK_EQ(id, 9u); CHECK_EQ(v[0], 300);
    REQUIRE(Net::PeerPursuitStats(id, v, cnt));
    CHECK_EQ(id, 4u); CHECK_EQ(v[0], 70); CHECK_EQ(cnt, 1u);
    Inject(MakePStats(5, 2, 9u, 999));          // a copy: dropped
    REQUIRE(Net::PursuitStatsOf(2, id, v, cnt));
    CHECK_EQ(v[0], 300); CHECK_EQ(cnt, 1u);
    Inject(MakePStats(6, 2, 9u, 400));
    REQUIRE(Net::PursuitStatsOf(2, id, v, cnt));
    CHECK_EQ(v[0], 400); CHECK_EQ(cnt, 2u);
    CHECK(!Net::PursuitStatsOf(3, id, v, cnt));    // ourselves
    Inject(MakePStats(7, 3, 1u, 5));            // our own, back from the host: ignored
    CHECK(!Net::PursuitStatsOf(3, id, v, cnt));
    REQUIRE(Net::PeerPursuitStats(id, v, cnt));
    CHECK_EQ(id, 4u);
}

TEST(multi_client_milestones_dedupe_per_slot) {
    Multi f(false);
    HelloPacket h = MakeHello("Host"); h.slot = 3; Inject(h);
    g_msCalls = 0; g_msFrom = -1;
    Net::OnMilestone = &CountMilestone;
    Inject(MakeMilestone(5, 2, 77u));
    CHECK_EQ(g_msCalls, 1); CHECK_EQ(g_msFrom, 2);
    Inject(MakeMilestone(6, 2, 77u));           // a copy of it
    CHECK_EQ(g_msCalls, 1);
    Inject(MakeMilestone(6, 0, 77u));           // the host's own, with the same id: another completion
    CHECK_EQ(g_msCalls, 2); CHECK_EQ(g_msFrom, 0);
    CHECK_STR(Net::SlotName(0), "Host");
    Net::OnMilestone = nullptr;
}

TEST(multi_client_milestone_before_the_players_hello) {
    Multi f(false);
    HelloPacket h = MakeHello("Host"); h.slot = 3; Inject(h);
    g_msCalls = 0;
    Net::OnMilestone = &CountMilestone;
    Inject(MakeMilestone(5, 2, 77u));           // relayed before player 2's hello
    CHECK_EQ(g_msCalls, 1);
    HelloPacket a = MakeHello("A", 2); a.h.from = 2; Inject(a);
    CHECK(Net::ExtraConnected(2));
    Inject(MakeMilestone(6, 2, 77u));           // a copy of it
    CHECK_EQ(g_msCalls, 1);
    Net::OnMilestone = nullptr;
}

TEST(multi_host_milestone_names_the_extra) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_msCalls = 0; g_msFrom = -1;
    Net::OnMilestone = &CountMilestone;
    Inject(MakeMilestone(5, 0, 77u), IP3);
    CHECK_EQ(g_msCalls, 1); CHECK_EQ(g_msFrom, 2);
    CHECK_STR(Net::SlotName(2), "B");
    Inject(MakeMilestone(5, 0, 77u));           // the partner's
    CHECK_EQ(g_msCalls, 2); CHECK_EQ(g_msFrom, 1);
    CHECK_STR(Net::SlotName(1), "A");
    CHECK_EQ(Net::PacketFrom(), 1);             // outside a packet: the partner
    Net::OnMilestone = nullptr;
}
