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

TEST(multi_host_keeps_events_to_partner) {
    Multi f(true);
    Inject(MakeHello("A"));
    Inject(MakeHello("B"), IP3);
    g_to.clear();
    Net::SendEvent(0x1234u, "e");
    CHECK(CountTo(PEER_IP, PKT_EVENT) >= 1);
    CHECK_EQ(CountTo(IP3, PKT_EVENT), 0);      // the extras don't follow the host into events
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
