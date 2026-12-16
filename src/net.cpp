#include <winsock2.h>
#include <ws2tcpip.h>
#include "net.h"
#include "tiresutil.h"
#include <vector>
#include <algorithm>
#include "netutil.h"
#ifdef MWT_DEVTOOLS
#include "netsimutil.h"
#endif
#include "config.h"
#include "log.h"
#include "logutil.h"
#include "joinutil.h"
#include "quickraceutil.h"
#include "qrcarutil.h"
#include <cstring>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "ws2_32.lib")

namespace {
    QrCars::Store g_qrCars;                 // quick race cars per slot: ours and the invitations' (qrcarutil.h)
    uint32_t g_overrideFrom[MAX_PLAYERS] = {};  // ... and the car they reported when it was set
    uint32_t g_carOverride[MAX_PLAYERS] = {};   // a quick race pick standing in for that slot's car (until they report it)
    CarInfo  g_overrideInfo[MAX_PLAYERS];
    QuickRace::Store g_qr;                  // quick race settings: ours and the invitations' (quickraceutil.h)
    int         g_lastEventContext = -1;    // race context of the last PKT_EVENT (-1 = not sent)
    int         g_lastEventFrom = 0;        // the Net slot of the player who sent it
    struct EventCar { uint32_t event, key, hash; };          // the car each invitation named (its sender's; key 0 = none)
    EventCar    g_eventCars[4] = {}; int g_eventCarNext = 0;
    int         g_lastRosterFrom = 0;       // ... and of the last PKT_ROSTER
    int         g_extraFrom = 0;            // host: the extra player whose packet Dispatch handles (0 = slot 1)
    int         g_relayFrom = 0;            // client: the other client whose relayed packet Dispatch handles (0 = the host)
    uint32_t    g_becamePrimaryAt[MAX_PLAYERS] = {};   // host: when that extra player took the primary's place
    bool        g_becamePrimary[MAX_PLAYERS] = {};
    NetUtil::EventPlayers g_eventPlayers;   // the other players the current event's AI make room for
    NetUtil::EventPlayers g_eventMoreAi;    // 1: the current event's races get more AI racers (16 skin slots everywhere)
    SOCKET      g_sock = INVALID_SOCKET;
    sockaddr_in g_peer{};
    bool        g_havePeer = false;     // host: learned from first packet; client: from config
    uint32_t    g_seq = 0;
    uint32_t    g_lastHello = 0, g_lastPing = 0;
    uint32_t    g_lastStateSeq = 0;
    NetStats    g_stats;
    Net::Snapshot g_latest, g_prev;
    char        g_err[128] = "";
    CarInfo     g_localCar{}, g_peerCar{};
    struct TimedSnap { double sendMs, recvMs; CarState s; };
    TimedSnap   g_ring[32];
    int         g_ringHead = 0, g_ringCount = 0;
    char        g_peerCarFile[MAX_PATH] = "";
    bool        g_haveLocalCar = false, g_havePeerCar = false;
    float       g_peerRain = 0, g_peerCloud = 0; uint32_t g_peerWeatherTick = 0;
    uint32_t    g_gridSlotEvent = 0, g_gridSlotTick = 0; float g_gridSlot[3] = {}; bool g_gridSlotRacer = false;
    uint32_t    g_lastCarSend = 0;

    // ---- the other players (more than two) ----
    // Host: slots 2..7 are its extra clients (slot 1 is the primary one: g_peer / g_stats / g_ring ...).
    // Client: every slot but ours and the host's (0), as the host relays them.
    // what one player sent us last that copies and late packets must not repeat
    struct Seen {
        uint32_t followSeq = 0;
        uint32_t carHitSeq = 0, wreckSeq = 0;   // PKT_CARHIT copies share a seq
    };
    struct Remote {
        bool        used = false;
        sockaddr_in addr{};                 // host: the client's address
        uint32_t    lastRecvTick = 0, connectedTick = 0, lastRelayTick = 0;
        std::string name;
        uint32_t    lastStateSeq = 0;
        Net::Snapshot latest;
        TimedSnap   ring[32];
        int         head = 0, count = 0;
        double      offEst = 0, offAt = 0; bool haveOff = false;
        CarInfo     car{}; bool haveCar = false;
        CarPacket   asmP{}; uint32_t asmId = 0, asmMask = 0;
        int         pingMs = -1;
        uint32_t    lastHitSeq = 0;             // the copies of a hit from this player
        uint32_t    instId = 0;                 // host: the hello's game instance id (a NAT rebind keeps it)
        Seen        seen;                       // kept for the primary slot too (its only use of a Remote)
    };
    Remote      g_rem[MAX_PLAYERS];
    int         g_selfSlot = 0;            // client: the slot the host gave us
    int         g_hostMaxPlayers = MAX_PLAYERS;
    // traffic bubbles (BubblePacket)
    uint32_t    g_bubbleAckTick[MAX_PLAYERS] = {};   // host: when each client last said it does bubbles
    int         g_bubbleSrc = -1; uint16_t g_bubbleMembers = 0; uint32_t g_bubbleTick = 0;   // client: the host's last word
    int         g_trafficFrom = 0;                   // the slot of the traffic / trailer packet being handled
    constexpr uint32_t BUBBLE_FRESH_MS = 6000;   // (a world load stalls a game for seconds)
    bool BubbleFresh();
    NetUtil::SlotMemory g_slotMem;              // host: who had which slot, for a player coming back
    bool NameInOtherSlot(int k, const std::string& name) {   // (they came back into another slot before this one timed out)
        for (int j = 2; j < MAX_PLAYERS; ++j) if (j != k && g_rem[j].used && !name.empty() && g_rem[j].name == name) return true;
        return false;
    }
    void ResetRemotes() {
        for (auto& r : g_rem) r = Remote{};
        g_slotMem = NetUtil::SlotMemory{};
        g_selfSlot = 0; g_hostMaxPlayers = MAX_PLAYERS;
        for (auto& t : g_bubbleAckTick) t = 0;
        for (auto& m : g_becamePrimary) m = false;
        g_eventPlayers = NetUtil::EventPlayers{}; g_eventMoreAi = NetUtil::EventPlayers{};
        g_bubbleSrc = -1; g_bubbleMembers = 0; g_bubbleTick = 0;
    }
    // what we kept from the last peer: a new connection (or another peer) starts without it
    void ResetPeerSessionState() {
        g_gridSlotEvent = g_gridSlotTick = 0; memset(g_gridSlot, 0, sizeof(g_gridSlot)); g_gridSlotRacer = false;
        Seen& s = g_rem[g_cfg.isHost ? 1 : 0].seen;
        Seen kept = s;                      // (the partner's were never reset)
        s = Seen{}; s.followSeq = kept.followSeq; s.carHitSeq = kept.carHitSeq; s.wreckSeq = kept.wreckSeq;
    }
    // the slot of the player whose packet Dispatch handles
    int PacketSlot() { return g_cfg.isHost ? (g_extraFrom ? g_extraFrom : 1) : g_relayFrom; }
    // what the players' games share with the whole group through the host
    bool Grouped(uint8_t type) {
        switch (type) {
        case PKT_FOLLOW: case PKT_ROADBLOCK: case PKT_BREAKER: case PKT_RACERDROP: case PKT_CRIBSTATS: case PKT_TIRES:
        case PKT_RESTART: case PKT_NISSKIP: return true;
        default: return false;
        }
    }

#ifdef MWT_TESTS
    // test build: a settable millisecond clock and a tap on everything SendRaw would send
    bool     g_testTickOn = false;
    uint32_t g_testTick = 0;
    void   (*g_testCapture)(const void*, int) = nullptr;
    void   (*g_testCaptureTo)(uint32_t, uint16_t, const void*, int) = nullptr;
    uint32_t Tick32() { return g_testTickOn ? g_testTick : GetTickCount(); }
    bool     SockReady() { return g_sock != INVALID_SOCKET || g_testCapture || g_testCaptureTo; }
#else
    inline uint32_t Tick32() { return GetTickCount(); }
    inline bool     SockReady() { return g_sock != INVALID_SOCKET; }
#endif
    bool BubbleFresh() { return g_bubbleTick && Tick32() - g_bubbleTick < BUBBLE_FRESH_MS; }
    // QueryPerformanceCounter milliseconds, wrapped to 32 bits. (A plain double -> uint32_t cast is
    // undefined once the PC has been up for more than 49.7 days.)
    uint32_t NowMs32() { return (uint32_t)(uint64_t)Net::NowMs(); }

#ifdef MWT_DEVTOOLS
    // Outgoing / incoming UDP delay, jitter, loss, duplicate and reorder (dev builds only).
    struct SimPkt { std::vector<char> data; sockaddr_in addr{}; uint32_t deliverAt = 0; bool outgoing = false; };
    CRITICAL_SECTION g_simCs;
    bool g_simCsInit = false, g_simOn = false, g_simLogged = false;
    NetSimUtil::Settings g_sim{};
    std::vector<SimPkt> g_simQ;
    uint32_t g_simRng = 0xA51C4E7Du;

    uint32_t SimRand() {
        uint32_t x = g_simRng;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        return g_simRng = x ? x : 1u;
    }

    void NetSimOnInit() {
        if (!g_simCsInit) { InitializeCriticalSection(&g_simCs); g_simCsInit = true; }
        // the keep-alive thread of the session being restarted may still be flushing the queue
        EnterCriticalSection(&g_simCs);
        g_sim = NetSimUtil::ClampSettings({
            g_cfg.netDelayMs, g_cfg.netJitterMs, g_cfg.netLossPercent,
            g_cfg.netDuplicatePercent, g_cfg.netReorderPercent
        });
        g_simOn = NetSimUtil::Enabled(g_sim);
        g_simQ.clear();
        LeaveCriticalSection(&g_simCs);
        if (g_simOn && !g_simLogged) {
            g_simLogged = true;
            LOG("NetSim: delay %d ms, jitter %d ms, loss %d%%, duplicate %d%%, reorder %d%% (dev only)",
                g_sim.delayMs, g_sim.jitterMs, g_sim.lossPercent, g_sim.duplicatePercent, g_sim.reorderPercent);
        }
    }

    void NetSimEnqueue(const void* data, int len, const sockaddr_in& addr, bool outgoing) {
        auto d = NetSimUtil::Decide(g_sim, SimRand(), SimRand(), SimRand(), SimRand(), SimRand());
        if (d.drop) return;
        uint32_t now = Tick32();
        for (int i = 0; i < d.copies; ++i) {
            SimPkt q;
            q.data.assign((const char*)data, (const char*)data + len);
            q.addr = addr;
            q.deliverAt = now + (uint32_t)d.delayMs[i];
            q.outgoing = outgoing;
            g_simQ.push_back(std::move(q));
        }
    }

    void NetSimFlushOutgoing() {
        if (!g_simOn || g_sock == INVALID_SOCKET) return;
        uint32_t now = Tick32();
        EnterCriticalSection(&g_simCs);
        for (size_t i = 0; i < g_simQ.size(); ) {
            if (!g_simQ[i].outgoing || (int32_t)(now - g_simQ[i].deliverAt) < 0) { ++i; continue; }
            SimPkt q = std::move(g_simQ[i]);
            g_simQ.erase(g_simQ.begin() + (ptrdiff_t)i);
            LeaveCriticalSection(&g_simCs);
            int r = sendto(g_sock, q.data.data(), (int)q.data.size(), 0, (sockaddr*)&q.addr, sizeof(q.addr));
            if (r == (int)q.data.size()) g_stats.packetsOut++;
            EnterCriticalSection(&g_simCs);
            now = Tick32();
        }
        LeaveCriticalSection(&g_simCs);
    }

    bool NetSimSend(const void* data, int len, const sockaddr_in& to) {
        if (!g_simOn) return false;
        EnterCriticalSection(&g_simCs);
        NetSimEnqueue(data, len, to, true);
        LeaveCriticalSection(&g_simCs);
        NetSimFlushOutgoing();
        return true;
    }

    bool NetSimTakeIncoming(const void* data, int len, const sockaddr_in& from) {
        if (!g_simOn) return false;
        EnterCriticalSection(&g_simCs);
        NetSimEnqueue(data, len, from, false);
        LeaveCriticalSection(&g_simCs);
        return true;
    }

    void Handle(const char* data, int len, const sockaddr_in& from); // existing, defined below

    void NetSimDeliverIncoming() {
        if (!g_simOn) return;
        uint32_t now = Tick32();
        EnterCriticalSection(&g_simCs);
        for (size_t i = 0; i < g_simQ.size(); ) {
            if (g_simQ[i].outgoing || (int32_t)(now - g_simQ[i].deliverAt) < 0) { ++i; continue; }
            SimPkt q = std::move(g_simQ[i]);
            g_simQ.erase(g_simQ.begin() + (ptrdiff_t)i);
            LeaveCriticalSection(&g_simCs);
            Handle(q.data.data(), (int)q.data.size(), q.addr);
            EnterCriticalSection(&g_simCs);
            now = Tick32();
        }
        LeaveCriticalSection(&g_simCs);
    }
#endif

    void FillHeader(PacketHeader& h, PacketType t);
    void SendRaw(const void* data, int len);
    void HandleFilePacket(uint16_t type, const char* buf, int len);
    void SendCar() {
        CarPacket p{};
        FillHeader(p.h, PKT_CAR);
        p.c = g_localCar;
        SendRaw(&p, sizeof(p));
        // the same in small pieces: they get through where a big datagram is dropped
        const uint8_t* src = (const uint8_t*)&g_localCar;
        const int total = (int)sizeof(CarInfo), chunk = (int)sizeof(((CarPartPacket*)0)->data);
        const int n = (total + chunk - 1) / chunk;
        for (int i = 0; i < n; ++i) {
            CarPartPacket q{};
            FillHeader(q.h, PKT_CARPART);
            q.id = g_localCar.carKey ^ g_localCar.customHash;
            q.index = (uint8_t)i; q.count = (uint8_t)n;
            int len = total - i * chunk; if (len > chunk) len = chunk;
            q.len = (uint16_t)len;
            memcpy(q.data, src + i * chunk, len);
            SendRaw(&q, sizeof(q));
        }
        g_lastCarSend = Tick32();
    }

    // Loading screens stall the render loop (no packets) for several seconds, so be generous.
    constexpr uint32_t TIMEOUT_MS = 15000;

    void FillHeader(PacketHeader& h, PacketType t) {
        h.magic = COOP_MAGIC;
        h.version = WIRE_VERSION;
        h.type = (uint8_t)t;
        h.from = g_cfg.isHost ? 0 : (uint8_t)g_selfSlot;
        h.seq = ++g_seq;
        h.timeMs = NowMs32();
    }

    bool  g_peerSaidBye = false;
    bool  g_leaving = false;   // we said bye: send nothing more (the peer would see us reconnect)
    bool  g_byeSent = false;
    bool  g_byeRecent = false; // the peer said bye: ignore its leftover packets for a moment
    uint32_t g_byeAt = 0;
    uint32_t g_peerInstId = 0;      // host: the primary client's game instance id
    volatile uint32_t g_lastTickCall = 0;   // last Net::Tick (the keep-alive thread pings while it stalls)
    bool g_pollAfterStall = false;  // this Poll reads packets queued while our frame loop was stalled
    // host: extras that just said bye - their packets still in flight must not make them the primary
    struct RecentBye { sockaddr_in a{}; uint32_t at = 0; bool used = false; };
    RecentBye g_xBye[4]; int g_xByeNext = 0;
    sockaddr_in g_byePeer{};
    constexpr uint32_t BYE_IGNORE_MS = 2000;

    void SendTo(const sockaddr_in& to, const void* data, int len) {
        if (!SockReady() || g_leaving) return;
#ifdef MWT_TESTS
        if (g_testCaptureTo) { g_testCaptureTo(ntohl(to.sin_addr.s_addr), ntohs(to.sin_port), data, len); g_stats.packetsOut++; return; }
        if (g_testCapture) { g_testCapture(data, len); g_stats.packetsOut++; return; }
#endif
#ifdef MWT_DEVTOOLS
        if (NetSimSend(data, len, to)) return;
#endif
        int r = sendto(g_sock, (const char*)data, len, 0, (const sockaddr*)&to, sizeof(to));
        if (r == len) g_stats.packetsOut++;
    }
    // What the host sends to its extra clients too: our car, presence, the world (weather, breakers), the
    // host's events and races (each extra joins them like the primary client does, with the host as its
    // partner: the event, its opponents' roster, names, progress, restarts, intro skips) and what the whole
    // group shares (follows, roadblocks). Hits, grid slots and files stay between
    // the host and its primary client (the extras get their traffic and the host's racers from SendTrafficTo).
    bool PrimaryOnly(const void* data, int len) {
        if (len < (int)sizeof(PacketHeader)) return true;
        switch (((const PacketHeader*)data)->type) {
        case PKT_HELLO: case PKT_STATE: case PKT_PING: case PKT_BYE: case PKT_CAR: case PKT_CARPART:
        case PKT_WEATHER: case PKT_BREAKER: case PKT_RACERDROP: case PKT_CRIBSTATS: case PKT_TIRES:
        case PKT_EVENT: case PKT_ROSTER: case PKT_RACERNAME: case PKT_RESTART: case PKT_NISSKIP: case PKT_RACEPROG:
        case PKT_FOLLOW: case PKT_ROADBLOCK: return false;
        default: return true;
        }
    }
    // to the partner; the host sends what is for everyone to its extra clients too
    void SendRaw(const void* data, int len) {
        if (!SockReady() || g_leaving) return;
        if (g_havePeer) SendTo(g_peer, data, len);
        if (!g_cfg.isHost || PrimaryOnly(data, len)) return;
        for (int k = 2; k < MAX_PLAYERS; ++k) if (g_rem[k].used) SendTo(g_rem[k].addr, data, len);
    }
    bool SameAddr(const sockaddr_in& a, const sockaddr_in& b) { return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port; }
    // host: one of its clients' packets on to the others, marked with that client's slot
    void Relay(int slot, const char* buf, int len) {
        if (!g_cfg.isHost || len > 1500 || len < (int)sizeof(PacketHeader)) return;
        char copy[1500]; memcpy(copy, buf, len);
        ((PacketHeader*)copy)->from = (uint8_t)slot;
        if (slot != 1 && g_havePeer && g_stats.connected) SendTo(g_peer, copy, len);
        for (int k = 2; k < MAX_PLAYERS; ++k) if (k != slot && g_rem[k].used) SendTo(g_rem[k].addr, copy, len);
    }
    bool Relayed(uint8_t type) { return type == PKT_HELLO || type == PKT_STATE || type == PKT_PING || type == PKT_CAR || type == PKT_CARPART || type == PKT_BYE; }
    void RelayBye(int slot) {
        PacketHeader bye{};
        bye.magic = COOP_MAGIC; bye.version = WIRE_VERSION; bye.type = PKT_BYE; bye.seq = 0; bye.timeMs = NowMs32();
        for (int i = 0; i < 2; ++i) Relay(slot, (const char*)&bye, sizeof(bye));
    }

    // the primary peer went silent for TIMEOUT_MS (Tick, or Poll when another player takes its place first)
    void PrimaryTimedOut() {
        LOG("Peer timed out");
        g_stats.connected = false;
        g_stats.pingMs = -1;
        g_latest.valid = g_prev.valid = false;
        if (g_cfg.isHost) { RelayBye(1); g_peerInstId = 0; }
    }

    // A random id for this game instance travels in the last 4 bytes of the hello name field (names
    // are at most 15 characters, so they are free). A hello that carries OUR id is our own packet
    // coming back (HostIP points at this PC): such a "peer" is refused.
    uint32_t InstanceId() {
        static uint32_t id = 0;
        if (!id) { LARGE_INTEGER q; QueryPerformanceCounter(&q); id = (uint32_t)q.LowPart ^ (GetCurrentProcessId() * 2654435761u) ^ GetTickCount(); if (!id) id = 1; }
        return id;
    }
    bool g_selfBlocked = false; sockaddr_in g_selfAddr{};

    HelloPacket MakeHello(int slot) {
        HelloPacket p{};
        FillHeader(p.h, PKT_HELLO);
        strncpy_s(p.name, 16, g_cfg.playerName.c_str(), _TRUNCATE);
        uint32_t id = InstanceId(); memcpy(p.name + 20, &id, 4);
        // Map blip colour is no longer sent here. The friend's paint lives in the car
        // customization record (PKT_CAR) as a part index, not RGB, so the blip stays
        // the game's own colour (peerColor = 0).
        p.slot = (uint8_t)slot;
        p.maxPlayers = (uint8_t)(g_cfg.isHost ? g_cfg.maxPlayers : 0);
        strncpy_s(p.modVersion, MWT_VERSION, _TRUNCATE);
        return p;
    }
    void SendHelloTo(const sockaddr_in& to, int slot) { HelloPacket p = MakeHello(slot); SendTo(to, &p, sizeof(p)); }
    // client: to the host; host: to each client with the slot it has
    void SendHello() {
        if (!g_cfg.isHost) { HelloPacket p = MakeHello(g_selfSlot); if (g_havePeer) SendTo(g_peer, &p, sizeof(p)); return; }
        if (g_havePeer) SendHelloTo(g_peer, 1);
        for (int k = 2; k < MAX_PLAYERS; ++k) if (g_rem[k].used) SendHelloTo(g_rem[k].addr, k);
    }

    std::string AddrToStr(const sockaddr_in& a) {
        char ip[64] = "?";
        inet_ntop(AF_INET, (void*)&a.sin_addr, ip, sizeof(ip));
        char buf[96];
        sprintf_s(buf, "%s:%u", ip, ntohs(a.sin_port));
        return buf;
    }

    // Another mod version: refused (host and client alike), and both players keep a red warning on screen
    // while it keeps trying (our hello back tells it our version). Its version comes from its hello.
    char g_verWarn[160] = ""; uint32_t g_verWarnAt = 0, g_verReplyAt = 0;
    // the warning gone: the error it left goes too (else a later connect failure reads as that old mismatch)
    void ClearVersionWarning() {
        if (g_verWarn[0] && !strcmp(g_err, g_verWarn)) g_err[0] = 0;
        g_verWarn[0] = 0;
    }
    void VersionRefused(const char* buf, int len, const sockaddr_in& from) {
        const PacketHeader* h = (const PacketHeader*)buf;
        if (!g_cfg.isHost && g_havePeer && from.sin_addr.s_addr != g_peer.sin_addr.s_addr) return;   // not our host
        char theirs[17] = "";
        if (h->type == PKT_HELLO && len >= (int)sizeof(HelloPacket)) {
            const char* v = ((const HelloPacket*)buf)->modVersion;
            for (int i = 0; i < 16 && v[i]; ++i) { if (v[i] < 0x20 || v[i] > 0x7E) { theirs[0] = 0; break; } theirs[i] = v[i]; theirs[i + 1] = 0; }
        } else if (h->type == PKT_HELLO) strcpy_s(theirs, "an older one");   // the builds before 1.10.3
        if (!theirs[0] && g_verWarn[0]) { g_verWarnAt = Tick32(); return; }   // keep what its hello said
        if (!theirs[0]) strcpy_s(theirs, "another one");
        char w[160];
        sprintf_s(w, "Version mismatch: you %s, %s %s. Everyone must update to the same version.",
                  MWT_VERSION, g_cfg.isHost ? "joining player" : "host", theirs);
        if (strcmp(w, g_verWarn)) { strcpy_s(g_verWarn, w); LOG("Net: %s (%s refused)", w, AddrToStr(from).c_str()); }
        strcpy_s(g_err, w);
        g_verWarnAt = Tick32();
        if (Tick32() - g_verReplyAt >= 1000) {   // our version back to it, so it shows the warning too
            g_verReplyAt = Tick32();
            SendHelloTo(from, g_cfg.isHost ? 0 : g_selfSlot);
        }
    }

    void Dispatch(const char* buf, int len, const sockaddr_in& from);
    void HandleExtra(int k, const char* buf, int len, const sockaddr_in& from);
    void ForwardXHit(int by, const char* buf, int len);
    void ForwardTraffic(int by, const char* buf, int len);
    int  ExtraByAddr(const sockaddr_in& a) {
        for (int k = 2; k < MAX_PLAYERS; ++k) if (g_rem[k].used && SameAddr(g_rem[k].addr, a)) return k;
        return -1;
    }
    int  PlayersNow() {    // host: itself, the primary client, the extra ones
        int n = 1 + (g_stats.connected ? 1 : 0);
        for (int k = 2; k < MAX_PLAYERS; ++k) if (g_rem[k].used) ++n;
        return n;
    }

    void Handle(const char* buf, int len, const sockaddr_in& from) {
        if (len < (int)sizeof(PacketHeader)) return;
        const PacketHeader* h = (const PacketHeader*)buf;
        if (h->magic != COOP_MAGIC) return;
        if (h->version != WIRE_VERSION) { VersionRefused(buf, len, from); return; }
        if (h->type == PKT_HELLO && (len < (int)sizeof(HelloPacket) ||   // the full version too: the wire hash can collide
            strncmp(((const HelloPacket*)buf)->modVersion, MWT_VERSION, sizeof(HelloPacket::modVersion)) != 0)) {
            VersionRefused(buf, len, from); return;
        }
        // after a bye, the leaving game may still send a few packets (and the bye's copies): don't
        // reconnect to it - only a fresh HELLO (the game started again) counts
        if (g_byeRecent && !(g_cfg.isHost && !SameAddr(from, g_byePeer))) {   // host: only the one who left
            if (Tick32() - g_byeAt >= BYE_IGNORE_MS) g_byeRecent = false;
            else if (h->type != PKT_HELLO) return;
        }

        if (g_selfBlocked && from.sin_addr.s_addr == g_selfAddr.sin_addr.s_addr && from.sin_port == g_selfAddr.sin_port) return;
        if (g_cfg.isHost && h->type == PKT_HELLO)       // a fresh hello: that game is back
            for (auto& b : g_xBye) { if (b.used && SameAddr(b.a, from)) b.used = false; }
        else if (g_cfg.isHost)
            for (auto& b : g_xBye) if (b.used) {
                if (Tick32() - b.at >= BYE_IGNORE_MS) b.used = false;
                else if (SameAddr(b.a, from)) return;
            }
        if (h->type == PKT_HELLO && len >= (int)sizeof(HelloPacket)) {
            uint32_t id = 0; memcpy(&id, ((const HelloPacket*)buf)->name + 20, 4);
            if (id && id == InstanceId()) {
                g_selfBlocked = true; g_selfAddr = from;
                sprintf_s(g_err, "that address is this PC itself - set the other player's IP");
                LOG("Net: %s (%s)", g_err, AddrToStr(from).c_str());
                return;
            }
        }
        if (g_cfg.isHost) {
            // Host: the first client is the primary one (or the same one again: the port may change after a
            // NAT rebind). More clients get the free slots 2..7 (MaxPlayers); when the primary one is gone,
            // the next client that talks takes its place.
            bool same = g_havePeer && SameAddr(g_peer, from);
            if (!same && h->type == PKT_HELLO && len >= (int)sizeof(HelloPacket)) {
                uint32_t id = 0; memcpy(&id, ((const HelloPacket*)buf)->name + 20, 4);
                if (id && g_havePeer && id == g_peerInstId) {
                    LOG("Host: the first client moved to %s (same game)", AddrToStr(from).c_str());
                    g_peer = from; same = true;
                } else if (id) {
                    for (int k = 2; k < MAX_PLAYERS; ++k) if (g_rem[k].used && g_rem[k].instId == id && !SameAddr(g_rem[k].addr, from)) {
                        LOG("Host: player %d moved to %s (same game)", k, AddrToStr(from).c_str());
                        g_rem[k].addr = from;
                    }
                }
            }
            bool stale = g_havePeer && (Tick32() - g_stats.lastRecvTick > TIMEOUT_MS);
            // Poll runs before Tick: tear the old primary down first, so whoever takes its place starts a fresh
            // session (sequence, ring, name, slot hello) instead of inheriting the stale one
            if (stale && g_stats.connected) PrimaryTimedOut();
            int ex = same ? -1 : ExtraByAddr(from);
            bool primaryFree = !g_havePeer || stale || (!g_stats.connected && (h->type == PKT_HELLO || ex >= 0));
            if (!same && ex >= 0 && primaryFree) {
                LOG("Host: player %d (%s) takes the place of the first client", ex, g_rem[ex].name.c_str());
                RelayBye(ex);                   // the others see it come back as slot 1
                g_rem[ex] = Remote{};
                g_becamePrimaryAt[ex] = Tick32(); g_becamePrimary[ex] = true;
                ex = -1;
            }
            if (ex >= 0) { HandleExtra(ex, buf, len, from); return; }
            if (!same && primaryFree) {
                g_peer = from;
                g_havePeer = true;
                g_peerInstId = 0;               // the old primary's id must not win the slot back (its hello sets it)
                LOG("Host: peer is now %s", AddrToStr(from).c_str());
            } else if (!same) {
                if (h->type != PKT_HELLO || len < (int)sizeof(HelloPacket)) return;   // only a hello opens a slot
                if (PlayersNow() >= g_cfg.maxPlayers) {
                    static uint32_t lastFullLog = 0;
                    if (Tick32() - lastFullLog > 10000) { lastFullLog = Tick32(); LOG("Host: %s wants to join - full (MaxPlayers %d)", AddrToStr(from).c_str(), g_cfg.maxPlayers); }
                    return;
                }
                bool used[MAX_PLAYERS];
                for (int k = 0; k < MAX_PLAYERS; ++k) used[k] = g_rem[k].used;
                int k = g_slotMem.Pick(((const HelloPacket*)buf)->name, used, 2, Tick32());
                if (k < 0) return;
                bool back = g_slotMem.KeptFor(k, ((const HelloPacket*)buf)->name, Tick32());
                g_slotMem.Forget(k);
                g_rem[k] = Remote{}; g_rem[k].used = true; g_rem[k].addr = from;
                g_rem[k].connectedTick = Tick32();
                LOG("Host: player %d %s from %s", k, back ? "came back" : "joined", AddrToStr(from).c_str());
                HandleExtra(k, buf, len, from);
                return;
            }
            if (Relayed(h->type) || Grouped(h->type)) {
                if (h->type != PKT_STATE || Tick32() - g_rem[1].lastRelayTick >= 30) {   // states: ~30 a second to the others
                    if (h->type == PKT_STATE) g_rem[1].lastRelayTick = Tick32();
                    Relay(1, buf, len);
                }
            }
        } else if (g_havePeer && from.sin_addr.s_addr != g_peer.sin_addr.s_addr) {
            return;     // the client only listens to the host it dialled
        } else if (h->from != 0) {
            // our bubble's owner's traffic (another client's, sent on by the host)
            if ((h->type == PKT_TRAFFIC || h->type == PKT_TRAILER) && h->from < MAX_PLAYERS && h->from == g_bubbleSrc && BubbleFresh()) {
                g_stats.packetsIn++;
                Dispatch(buf, len, from);
                return;
            }
            // another client's pursuit stats, milestones ... (Dispatch knows it by its slot); its hits on our cars
            bool onOurCar = (h->type == PKT_CARHIT || h->type == PKT_CARHOLD) && h->from < MAX_PLAYERS && g_rem[h->from].used;
            if (h->from < MAX_PLAYERS && h->from != g_selfSlot && (Grouped(h->type) || onOurCar)) {
                g_relayFrom = h->from;
                Dispatch(buf, len, from);
                g_relayFrom = 0;
                return;
            }
            // another client, relayed by the host
            if (h->from < MAX_PLAYERS && h->from != g_selfSlot && (Relayed(h->type) || (h->type == PKT_XHIT && g_rem[h->from].used)))
                HandleExtra(h->from, buf, len, from);
            return;
        }

        g_stats.packetsIn++;
        g_stats.lastRecvTick = Tick32();
        if (!g_stats.connected) {
            g_stats.connected = true;
            g_peerSaidBye = false;
            g_lastStateSeq = 0; // the peer may have restarted and begun counting from 1 again
            ResetPeerSessionState();
            g_ringCount = 0;
            g_latest.valid = g_prev.valid = false;
            g_stats.peerAddr = AddrToStr(from);
            g_stats.connectedTick = Tick32(); g_stats.peerHearsUsTick = 0;
            LOG("Connected to peer %s", g_stats.peerAddr.c_str());
            if (!g_cfg.isHost) ClearVersionWarning();   // our host has our version now
            if (g_cfg.isHost && h->type != PKT_HELLO) SendHelloTo(g_peer, 1);   // its slot (it may have been an extra player before)
        }
        Dispatch(buf, len, from);
    }

    void Dispatch(const char* buf, int len, const sockaddr_in& from) {
        const PacketHeader* h = (const PacketHeader*)buf;
        switch (h->type) {
        case PKT_HELLO: {
            if (len < (int)sizeof(HelloPacket)) return;
            const HelloPacket* p = (const HelloPacket*)buf;
            char name[25]; memcpy(name, p->name, 24); name[24] = 0; name[16] = 0;   // 16..23 carry the colour and the instance id
            uint32_t color = (uint8_t)p->name[19] == 0xC0
                ? 0xFF000000u | ((uint32_t)(uint8_t)p->name[16] << 16) | ((uint32_t)(uint8_t)p->name[17] << 8) | (uint8_t)p->name[18] : 0;
            if (color != g_stats.peerColor) { g_stats.peerColor = color; LOG("Peer colour: %06X%s", color & 0xFFFFFF, color ? "" : " (game colour)"); }
            if (g_cfg.isHost) memcpy(&g_peerInstId, p->name + 20, 4);
            if (g_stats.peerName != name) {
                g_stats.peerName = name;
                LOG("Peer name: %s", name);
            }
            if (g_cfg.isHost) SendHelloTo(g_peer, 1);   // reply so client learns our name (and its slot)
            else {
                if (p->slot >= 1 && p->slot < MAX_PLAYERS && p->slot != g_selfSlot) {
                    LOG("Net: the host made us player %d", p->slot);
                    g_selfSlot = p->slot;
                    g_rem[g_selfSlot] = Remote{};
                }
                if (p->maxPlayers >= 2 && p->maxPlayers <= MAX_PLAYERS) g_hostMaxPlayers = p->maxPlayers;
            }
            break;
        }
        case PKT_PING: {
            if (len < (int)sizeof(PingPacket)) return;
            g_stats.peerHearsUsTick = Tick32();     // the peer pings only while it receives us
            PingPacket pong{};
            FillHeader(pong.h, PKT_PONG);
            pong.echoTimeMs = h->timeMs;
            SendRaw(&pong, sizeof(pong));
            break;
        }
        case PKT_PONG: {
            if (len < (int)sizeof(PingPacket)) return;
            const PingPacket* p = (const PingPacket*)buf;
            int rtt = (int)(NowMs32() - p->echoTimeMs);
            if (rtt < 0 || rtt > 60000) break;   // not an echo of one of our pings
            g_stats.peerHearsUsTick = Tick32();     // our ping reached them
            if (g_pollAfterStall) break;            // it waited in the socket while we stalled: not a ping time
            g_stats.pingMs = (g_stats.pingMs < 0) ? rtt : (g_stats.pingMs * 3 + rtt) / 4;
            break;
        }
        case PKT_STATE: {
            if (len < (int)sizeof(StatePacket)) return;
            const StatePacket* p = (const StatePacket*)buf;
            if (!NetUtil::ValidCarState(p->s)) return;   // NaN / absurd numbers must not reach the game
            // Drop late / duplicate packets, but a big jump backwards means the peer restarted.
            if (h->seq <= g_lastStateSeq && g_lastStateSeq - h->seq < 300) return;
            g_lastStateSeq = h->seq;
            if (p->s.hasCar) {   // interpolation history (a "no car" state, e.g. their pause menu, has no position)
                double recv = Net::LocalClockMs();
                if (g_ringCount > 0) {
                    const TimedSnap& last = g_ring[(g_ringHead + 31) % 32];
                    double sms = (double)p->s.simTime * 1000.0;
                    if (sms < last.sendMs - 5000 || sms > last.sendMs + 5000) g_ringCount = 0; // peer restarted / reloaded
                }
                TimedSnap& t = g_ring[g_ringHead];
                t.sendMs = (double)p->s.simTime * 1000.0;   // sender's simulation clock
                t.recvMs = recv;
                t.s = p->s;
                g_ringHead = (g_ringHead + 1) % 32;
                if (g_ringCount < 32) ++g_ringCount;
            }
            g_prev = g_latest;
            g_latest.valid = true;
            g_latest.recvTick = Tick32();
            g_latest.seq = h->seq;
            g_latest.s = p->s;
            break;
        }
        case PKT_CARPART: {
            if (len < (int)sizeof(CarPartPacket)) return;
            const CarPartPacket* q = (const CarPartPacket*)buf;
            static CarPacket asm_{}; static uint32_t asmId = 0, asmMask = 0;
            const int total = (int)sizeof(CarInfo), chunk = (int)sizeof(q->data);
            if (q->count == 0 || q->count > 8 || q->index >= q->count || q->len > chunk || q->index * chunk + q->len > total) return;
            if (q->id != asmId) { asmId = q->id; asmMask = 0; }
            memcpy((uint8_t*)&asm_.c + q->index * chunk, q->data, q->len);
            asmMask |= 1u << q->index;
            if (asmMask != (1u << q->count) - 1) return;
            asmMask = 0;
            asm_.h = q->h; asm_.h.type = PKT_CAR;
            if (g_havePeerCar && asm_.c.carKey == g_peerCar.carKey && asm_.c.customHash == g_peerCar.customHash) return;   // nothing new
            Handle((const char*)&asm_, (int)sizeof(asm_), from);                    // as if the whole packet came
            return;
        }
        case PKT_CAR: {
            if (len < (int)sizeof(CarPacket)) return;
            const CarPacket* p = (const CarPacket*)buf;
            if (!g_havePeerCar || p->c.carKey != g_peerCar.carKey || p->c.customHash != g_peerCar.customHash)
                LOG("Peer car: key %08X custom %s (hash %08X)", p->c.carKey, p->c.hasCustom ? "yes" : "no", p->c.customHash);
            if (!g_havePeerCar || p->c.carKey != g_peerCar.carKey || p->c.customHash != g_peerCar.customHash) {
                // remember it for the next launch: races load before the peer is driving
                FILE* f = nullptr;
                if (fopen_s(&f, g_peerCarFile, "wb") == 0 && f) { fwrite(&p->c, sizeof(CarInfo), 1, f); fclose(f); }
            }
            g_peerCar = p->c;
            g_havePeerCar = p->c.carKey != 0;
            break;
        }
        case PKT_TRAFFIC: {
            if (len < (int)offsetof(TrafficPacket, e)) return;
            const TrafficPacket* p = (const TrafficPacket*)buf;
            int n = p->count;
            if (n > MAX_TRAFFIC_PER_PACKET || len < (int)(offsetof(TrafficPacket, e) + n * sizeof(TrafficEntry))) return;
            if (!NetUtil::FiniteWithin(&p->simTime, 1, NetUtil::MAX_SIMTIME_S)) return;
            for (int i = 0; i < n; ++i) if (!NetUtil::ValidTrafficEntry(p->e[i])) return;
            g_trafficFrom = g_cfg.isHost ? 1 : h->from;
            if (Net::OnTraffic) Net::OnTraffic(p->e, n, (double)p->simTime * 1000.0);
            g_trafficFrom = 0;
            break;
        }
        case PKT_TRAILER: {
            if (len < (int)offsetof(TrailerPacket, e)) return;
            const TrailerPacket* p = (const TrailerPacket*)buf;
            int n = p->count;
            if (n > MAX_TRAILERS_PER_PACKET || len < (int)(offsetof(TrailerPacket, e) + n * sizeof(TrailerEntry))) return;
            if (!NetUtil::FiniteWithin(&p->simTime, 1, NetUtil::MAX_SIMTIME_S)) return;
            for (int i = 0; i < n; ++i) if (!NetUtil::ValidTrailerEntry(p->e[i])) return;
            g_trafficFrom = g_cfg.isHost ? 1 : h->from;
            if (Net::OnTrailers) Net::OnTrailers(p->e, n, (double)p->simTime * 1000.0);
            g_trafficFrom = 0;
            break;
        }
        case PKT_EVENT: {
            if (len < (int)sizeof(EventPacket)) return;
            const EventPacket* p = (const EventPacket*)buf;
            char id[41]; memcpy(id, p->eventId, 40); id[40] = 0;
            // the sender repeats the invitation every 1.5 s: log the first copy only
            static uint32_t lastEv = 0; static DWORD lastEvAt = 0;
            DWORD nowEv = GetTickCount();
            if (LogUtil::ShouldLogPeerEvent(p->eventHash, lastEv, lastEvAt ? nowEv - lastEvAt : 0xFFFFFFFFu)) {
                LOG("Peer started event %s (%08X)", id, p->eventHash);
                lastEv = p->eventHash; lastEvAt = nowEv;
            }
            g_lastEventContext = JoinUtil::ContextFromWire((uint8_t)p->eventId[39]);
            int players = NetUtil::EventPlayersFromWire((uint8_t)p->eventId[38]);
            if (players >= 0) g_eventPlayers.Take(p->eventHash, players, Tick32(), !g_cfg.isHost);
            int moreAi = NetUtil::EventPlayersFromWire((uint8_t)p->eventId[37]);
            if (moreAi >= 0) g_eventMoreAi.Take(p->eventHash, moreAi, Tick32(), !g_cfg.isHost);
            g_qr.Received(p->eventHash, p->quickRace[0] == 1 ? p->quickRace + 1 : nullptr);   // passed on with our own invitation too
            g_qrCars.Received(p->eventHash, p->qrCarFor);
            g_lastEventFrom = g_cfg.isHost ? (g_extraFrom ? g_extraFrom : 1) : 0;
            {   // (another player's invitation: their car is not our partner car - nothing to wait for)
                EventCar* e = nullptr;
                for (EventCar& c : g_eventCars) if (c.event == p->eventHash) e = &c;
                if (!e) { e = &g_eventCars[g_eventCarNext]; g_eventCarNext = (g_eventCarNext + 1) % 4; *e = EventCar{ p->eventHash, 0, 0 }; }
                if (!g_extraFrom) { e->key = p->carKey; e->hash = p->carHash; }   // (a third player's copy keeps the partner's car)
            }
            if (Net::OnEvent) Net::OnEvent(p->eventHash, id);
            break;
        }
        case PKT_FILE: case PKT_FILEREQ:
            HandleFilePacket(h->type, buf, len);
            break;
        case PKT_FOLLOW: {
            if (len < (int)sizeof(FollowPacket)) return;
            const FollowPacket* f = (const FollowPacket*)buf;
            uint32_t& lastSeq = g_rem[PacketSlot()].seen.followSeq;
            if (f->seq == lastSeq) return;
            lastSeq = f->seq;
            const float* all[4] = { f->pos, f->fwd, f->right, f->quat };
            for (int k = 0; k < 4; ++k) for (int i = 0; i < (k == 3 ? 4 : 3); ++i) if (!std::isfinite(all[k][i]) || fabsf(all[k][i]) > 1e5f) return;
            if (Net::OnFollow) Net::OnFollow(f->pos, f->fwd, f->right, f->quat);
            break;
        }
        case PKT_RACEPROG: {
            const int head = (int)offsetof(RaceProgPacket, e);
            if (len < head || g_cfg.isHost) return;
            const RaceProgPacket* r = (const RaceProgPacket*)buf;
            int n = r->count;
            if (n > MAX_RACEPROG || len < head + n * (int)sizeof(RaceProgEntry)) return;
            RaceProgEntry ok[MAX_RACEPROG]; int k = 0;
            for (int i = 0; i < n; ++i) {
                RaceProgEntry e; memcpy(&e, (const uint8_t*)buf + head + i * sizeof(RaceProgEntry), sizeof(e));
                if (!std::isfinite(e.pct) || !std::isfinite(e.lapPct) || !std::isfinite(e.toNext) ||
                    e.pct < -1.f || e.pct > 101.f || e.lapPct < -1.f || e.lapPct > 101.f || e.toNext < 0.f || e.toNext > 1e5f ||
                    e.laps < 0 || e.laps > 200 || e.cps < 0 || e.cps > 2000) continue;
                ok[k++] = e;
            }
            if (Net::OnRaceProg) Net::OnRaceProg(ok, k);
            break;
        }
        case PKT_GRIDSLOT: {
            if (len < (int)sizeof(GridSlotPacket) || g_cfg.isHost) return;
            const GridSlotPacket* p = (const GridSlotPacket*)buf;
            float pos[3]; memcpy(pos, p->pos, sizeof(pos));
            if (!p->eventHash || !NetUtil::FiniteWithin(pos, 3, NetUtil::MAX_POS)) return;
            if (fabsf(pos[0]) + fabsf(pos[1]) + fabsf(pos[2]) <= 1.f) return;      // 0,0,0: never placed
            if (p->eventHash != g_gridSlotEvent || memcmp(pos, g_gridSlot, sizeof(pos)))
                LOG("Net: the host's grid slot for us in event %08X: %.1f %.1f %.1f (%s)", p->eventHash, pos[0], pos[1], pos[2],
                    p->fromRacer ? "the slot its race gave our racer" : "a free slot of its grid");
            g_gridSlotEvent = p->eventHash; memcpy(g_gridSlot, pos, sizeof(pos)); g_gridSlotRacer = p->fromRacer != 0;
            g_gridSlotTick = Tick32() ? Tick32() : 1;
            break;
        }
        case PKT_ROADBLOCK: {
            if (len < (int)sizeof(RoadblockPacket)) return;
            RoadblockPacket p; memcpy(&p, buf, sizeof(p));
            if (p.alive > Net::RB_MSG_DODGED) return;
            if (p.alive == Net::RB_MSG_ALIVE ? !Roadblock::ValidDesc(p.d) : !p.d.id) return;
            int rs = PacketSlot();      // every game counts its ids alike: another player's get its slot on top
            if (rs != Net::PrimarySlot()) p.d.id ^= (uint32_t)rs << 28;
            if (Net::OnRoadblock) Net::OnRoadblock(p.d, p.alive, p.alive == Net::RB_MSG_ALIVE && p.ownerDodged != 0);
            break;
        }
        case PKT_WEATHER: {
            if (len < (int)sizeof(WeatherPacket) || g_cfg.isHost) return;
            const WeatherPacket* w = (const WeatherPacket*)buf;
            if (!std::isfinite(w->rain) || !std::isfinite(w->cloud) || w->rain < -2.f || w->rain > 2.f || w->cloud < -2.f || w->cloud > 2.f) return;
            g_peerRain = w->rain; g_peerCloud = w->cloud; g_peerWeatherTick = Tick32();
            break;
        }
        case PKT_CARHIT: {
            if (len < (int)sizeof(CarHitPacket)) return;
            const CarHitPacket* p = (const CarHitPacket*)buf;
            Seen& seen = g_rem[PacketSlot()].seen;
            if (p->pad & CARHIT_WRECKED) {   // its own repeats: not mixed into the hits' (a hit between two copies of one)
                if (p->hitSeq == seen.wreckSeq) return;
                seen.wreckSeq = p->hitSeq;
                if (Net::OnCarWreck) Net::OnCarWreck(p->id);
                break;
            }
            if (p->hitSeq == seen.carHitSeq) return;
            seen.carHitSeq = p->hitSeq;
            if (std::isfinite(p->dv[0]) && std::isfinite(p->dv[1]) && std::isfinite(p->dv[2]) && Net::OnCarHit) Net::OnCarHit(p->id, p->dv);
            break;
        }
        case PKT_RACERDROP: {
            if (len < (int)sizeof(RacerDropPacket)) return;
            const RacerDropPacket* p = (const RacerDropPacket*)buf;
            if (p->eventHash && p->slots && Net::OnRacerDrop) Net::OnRacerDrop(p->eventHash, p->slots);
            break;
        }
        case PKT_CRIBSTATS: {
            if (len < (int)sizeof(CribStatsPacket)) return;
            const CribStatsPacket* p = (const CribStatsPacket*)buf;
            if (!NetUtil::ValidCribStats(p->pct, p->bounty, p->cash)) return;
            if (Net::OnCribStats) Net::OnCribStats(PacketSlot(), p->pct, p->bounty, p->cash);
            break;
        }
        case PKT_TIRES: {
            if (len < (int)sizeof(TiresPacket)) return;
            const TiresPacket* p = (const TiresPacket*)buf;
            if (!Tires::Valid(p->state)) return;
            if (Net::OnTires) Net::OnTires(PacketSlot(), p->state, p->stamp);
            break;
        }
        case PKT_BREAKER: {
            if (len < (int)sizeof(BreakerPacket)) return;
            const BreakerPacket* p = (const BreakerPacket*)buf;
            for (float f : p->pos) if (!std::isfinite(f) || f < -100000.f || f > 100000.f) return;
            if (!std::isfinite(p->radius) || p->radius <= 0.f || p->radius > 200.f) return;
            if (Net::OnBreaker) Net::OnBreaker(p->pos, p->radius);
            break;
        }
        case PKT_CARHOLD: {
            if (len < (int)sizeof(CarHoldPacket)) return;
            const CarHoldPacket* p = (const CarHoldPacket*)buf;
            for (float f : p->pos) if (!std::isfinite(f)) return;
            for (float f : p->rot) if (!std::isfinite(f)) return;
            for (float f : p->linVel) if (!std::isfinite(f)) return;
            for (float f : p->angVel) if (!std::isfinite(f)) return;
            if (Net::OnCarHold) Net::OnCarHold(*p);
            break;
        }
        case PKT_XHIT:          // host: the first client hit another client's car
            if (g_cfg.isHost) ForwardXHit(1, buf, len);
            break;
        case PKT_BUBBLE:
            if (len < (int)sizeof(BubblePacket)) return;
            if (g_cfg.isHost) g_bubbleAckTick[1] = Tick32() ? Tick32() : 1;
            else if (h->from == 0) {
                const BubblePacket* p = (const BubblePacket*)buf;
                if (p->source >= MAX_PLAYERS) return;
                uint16_t members = (uint16_t)(p->members & ~(1u << g_selfSlot) & ((1u << MAX_PLAYERS) - 2));
                if (p->source != g_bubbleSrc || members != g_bubbleMembers)
                    LOG("Net: traffic bubble - we show %s traffic%s (members %02X)", p->source == 0 ? "the host's" : p->source == g_selfSlot ? "our own" : "another player's",
                        members ? ", and send ours to other players" : "", (unsigned)members);
                g_bubbleSrc = p->source; g_bubbleMembers = members;
                g_bubbleTick = Tick32() ? Tick32() : 1;
            }
            break;
        case PKT_XFWD:
            if (g_cfg.isHost) ForwardTraffic(1, buf, len);
            break;
        case PKT_HIT: {
            if (len < (int)sizeof(HitPacket)) return;
            const HitPacket* p = (const HitPacket*)buf;
            static uint32_t lastHit = 0;
            if (p->hitSeq == lastHit) return;                    // a copy of one we already applied
            lastHit = p->hitSeq;
            if (std::isfinite(p->dv[0]) && std::isfinite(p->dv[1]) && std::isfinite(p->dv[2]) && Net::OnHit) Net::OnHit(p->dv);
            break;
        }
        case PKT_NISSKIP: {
            if (len < (int)sizeof(EventPacket)) return;
            if (Net::OnNisSkip) Net::OnNisSkip(((const EventPacket*)buf)->eventHash);
            break;
        }
        case PKT_RESTART: {
            if (len < (int)sizeof(EventPacket)) return;
            const EventPacket* p = (const EventPacket*)buf;
            if (Net::OnRestart) { uint32_t seq = 0; memcpy(&seq, p->eventId, 4); Net::OnRestart(p->eventHash, seq); }
            break;
        }
        case PKT_RACERNAME: {
            if (len < (int)sizeof(RacerNamePacket)) return;
            const RacerNamePacket* p = (const RacerNamePacket*)buf;
            char nm[31]; memcpy(nm, p->name, 30); nm[30] = 0;
            if (Net::OnRacerName) Net::OnRacerName(p->id, nm);
            break;
        }
        case PKT_ROSTER: {
            if (len < (int)sizeof(RosterPacket)) return;
            g_lastRosterFrom = g_cfg.isHost ? (g_extraFrom ? g_extraFrom : 1) : 0;
            if (Net::OnRoster) Net::OnRoster(*(const RosterPacket*)buf);
            break;
        }
        case PKT_BYE:
            g_byeAt = Tick32();
            g_byeRecent = true; g_byePeer = from;
            g_peerSaidBye = true;
            LOG("Peer said bye");
            g_stats.connected = false;
            g_latest.valid = g_prev.valid = false;
            if (g_cfg.isHost) { g_havePeer = false; g_peerInstId = 0; }
            break;
        }
    }
}

namespace {
    // A packet of an extra player (host: straight from that client; client: relayed by the host with its slot).
    void RecvHitFrom(int k, const char* buf, int len) {
        if (len < (int)sizeof(HitPacket)) return;
        const HitPacket* p = (const HitPacket*)buf;
        Remote& r = g_rem[k];
        if (p->hitSeq == r.lastHitSeq) return;               // a copy of one we already applied
        r.lastHitSeq = p->hitSeq;
        if (std::isfinite(p->dv[0]) && std::isfinite(p->dv[1]) && std::isfinite(p->dv[2]) && Net::OnHitFrom) Net::OnHitFrom(k, p->dv);
    }
    // host: a client's hit on another client's car goes on to that client (h.from stays the hitter)
    void ForwardXHit(int by, const char* buf, int len) {
        if (len < (int)sizeof(XHitPacket)) return;
        XHitPacket p; memcpy(&p, buf, sizeof(p));
        p.hit.h.from = (uint8_t)by;                     // who really sent it
        int to = p.to;
        if (to == by || to <= 0 || to >= MAX_PLAYERS) return;
        if (to == 1) { if (g_havePeer && g_stats.connected) SendTo(g_peer, &p, sizeof(p)); }
        else if (g_rem[to].used) SendTo(g_rem[to].addr, &p, sizeof(p));
    }

    // host: a client's traffic for another client of its bubble (or its hit on that client's car) goes on to
    // that client, marked with the sender's slot
    void ForwardTraffic(int by, const char* buf, int len) {
        constexpr int hs = (int)sizeof(FwdPacket);
        if (len < hs + (int)sizeof(PacketHeader) || len - hs > 1400) return;
        const FwdPacket* f = (const FwdPacket*)buf;
        int to = f->to;
        if (to == by || to <= 0 || to >= MAX_PLAYERS) return;
        char inner[1400]; int n = len - hs;
        memcpy(inner, buf + hs, n);
        PacketHeader* ih = (PacketHeader*)inner;
        if (ih->magic != COOP_MAGIC || ih->version != WIRE_VERSION || !NetUtil::Forwardable(ih->type)) return;
        ih->from = (uint8_t)by;
        if (to == 1) { if (g_havePeer && g_stats.connected) SendTo(g_peer, inner, n); }
        else if (g_rem[to].used) SendTo(g_rem[to].addr, inner, n);
    }

    void HandleExtra(int k, const char* buf, int len, const sockaddr_in& from) {
        const PacketHeader* h = (const PacketHeader*)buf;
        Remote& r = g_rem[k];
        if (!r.used) {          // client: a player the host relays for the first time
            if (h->type == PKT_BYE) return;
            Seen seen = r.seen;         // (their relayed group packets may have come first)
            r = Remote{}; r.used = true; r.addr = from; r.connectedTick = Tick32(); r.seen = seen;
            LOG("Net: player %d is here", k);
        }
        r.lastRecvTick = Tick32();
        if (g_cfg.isHost && (Relayed(h->type) || Grouped(h->type))) {
            if (h->type != PKT_STATE || Tick32() - r.lastRelayTick >= 30) {
                if (h->type == PKT_STATE) r.lastRelayTick = Tick32();
                Relay(k, buf, len);
            }
        }
        switch (h->type) {
        case PKT_HELLO: {
            if (len < (int)sizeof(HelloPacket)) return;
            const HelloPacket* p = (const HelloPacket*)buf;
            char name[17]; memcpy(name, p->name, 16); name[16] = 0;
            if (r.name != name) { r.name = name; LOG("Net: player %d is %s", k, name); }
            memcpy(&r.instId, p->name + 20, 4);
            if (g_cfg.isHost) SendHelloTo(r.addr, k);
            break;
        }
        case PKT_PING: {
            if (!g_cfg.isHost || len < (int)sizeof(PingPacket)) return;
            PingPacket pong{};
            FillHeader(pong.h, PKT_PONG);
            pong.echoTimeMs = h->timeMs;
            SendTo(r.addr, &pong, sizeof(pong));
            break;
        }
        case PKT_HIT:           // host: an extra client hit our car (we are its partner)
            if (g_cfg.isHost) RecvHitFrom(k, buf, len);
            break;
        case PKT_BUBBLE:
            if (g_cfg.isHost && len >= (int)sizeof(BubblePacket)) g_bubbleAckTick[k] = Tick32() ? Tick32() : 1;
            break;
        case PKT_XFWD:
            if (g_cfg.isHost) ForwardTraffic(k, buf, len);
            break;
        case PKT_XHIT:
            if (g_cfg.isHost) ForwardXHit(k, buf, len);
            else if (len >= (int)sizeof(XHitPacket) && ((const XHitPacket*)buf)->to == g_selfSlot) RecvHitFrom(k, buf, len);
            break;
        case PKT_PONG: {
            if (!g_cfg.isHost || len < (int)sizeof(PingPacket)) return;
            int rtt = (int)(NowMs32() - ((const PingPacket*)buf)->echoTimeMs);
            if (rtt >= 0 && rtt <= 60000) r.pingMs = r.pingMs < 0 ? rtt : (r.pingMs * 3 + rtt) / 4;
            break;
        }
        case PKT_STATE: {
            if (len < (int)sizeof(StatePacket)) return;
            const StatePacket* p = (const StatePacket*)buf;
            if (!NetUtil::ValidCarState(p->s)) return;
            if (h->seq <= r.lastStateSeq && r.lastStateSeq - h->seq < 300) return;
            r.lastStateSeq = h->seq;
            if (p->s.hasCar) {
                double sms = (double)p->s.simTime * 1000.0;
                if (r.count > 0) {
                    const TimedSnap& last = r.ring[(r.head + 31) % 32];
                    if (sms < last.sendMs - 5000 || sms > last.sendMs + 5000) r.count = 0;
                }
                TimedSnap& t = r.ring[r.head];
                t.sendMs = sms; t.recvMs = Net::LocalClockMs(); t.s = p->s;
                r.head = (r.head + 1) % 32;
                if (r.count < 32) ++r.count;
            }
            r.latest.valid = true; r.latest.recvTick = Tick32(); r.latest.seq = h->seq; r.latest.s = p->s;
            break;
        }
        case PKT_CARPART: {
            if (len < (int)sizeof(CarPartPacket)) return;
            const CarPartPacket* q = (const CarPartPacket*)buf;
            const int total = (int)sizeof(CarInfo), chunk = (int)sizeof(q->data);
            if (q->count == 0 || q->count > 8 || q->index >= q->count || q->len > chunk || q->index * chunk + q->len > total) return;
            if (q->id != r.asmId) { r.asmId = q->id; r.asmMask = 0; }
            memcpy((uint8_t*)&r.asmP.c + q->index * chunk, q->data, q->len);
            r.asmMask |= 1u << q->index;
            if (r.asmMask != (1u << q->count) - 1) return;
            r.asmMask = 0;
            if (r.asmP.c.carKey && (!r.haveCar || r.asmP.c.customHash != r.car.customHash || r.asmP.c.carKey != r.car.carKey)) {
                r.car = r.asmP.c; r.haveCar = true;
                LOG("Net: player %d drives car key %08X", k, r.car.carKey);
            }
            break;
        }
        case PKT_CAR: {
            if (len < (int)sizeof(CarPacket)) return;
            const CarPacket* p = (const CarPacket*)buf;
            if (!p->c.carKey) return;
            if (!r.haveCar || p->c.carKey != r.car.carKey || p->c.customHash != r.car.customHash)
                LOG("Net: player %d drives car key %08X", k, p->c.carKey);
            r.car = p->c; r.haveCar = true;
            break;
        }
        case PKT_BYE:
            LOG("Net: player %d (%s) left", k, r.name.c_str());
            if (g_cfg.isHost) {
                RecentBye& b = g_xBye[g_xByeNext++ % 4]; b.a = from; b.at = Tick32(); b.used = true;
                if (!NameInOtherSlot(k, r.name)) g_slotMem.Remember(k, r.name.c_str(), Tick32());
            }
            r = Remote{};
            break;
        case PKT_CARHIT: case PKT_CARHOLD:      // host: about our own cars - handled as the primary client's
        case PKT_EVENT: case PKT_ROSTER:        // host: an event this player started (we join it and invite the rest)
        case PKT_FOLLOW: case PKT_ROADBLOCK:    // host: the group's (relayed above)
        case PKT_BREAKER: case PKT_RESTART: case PKT_NISSKIP: case PKT_RACERDROP: case PKT_CRIBSTATS: case PKT_TIRES:
            if (g_cfg.isHost) { g_extraFrom = k; Dispatch(buf, len, from); g_extraFrom = 0; }
            break;
        default: break;   // the extra players don't run traffic for the others
        }
    }
}

static bool Resolve(const std::string& host, sockaddr_in& out) {
    out = sockaddr_in{};
    out.sin_family = AF_INET;
    out.sin_port = htons((u_short)g_cfg.port);
    if (inet_pton(AF_INET, host.c_str(), &out.sin_addr) == 1) return true;
    addrinfo hints{}, *res = nullptr; // allow hostnames too
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    out.sin_addr = ((sockaddr_in*)res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return true;
}

void Net::SetDataDir(const char* dir) {
    sprintf_s(g_peerCarFile, "%sMWTogether.peercar.bin", dir);
    FILE* f = nullptr;
    if (fopen_s(&f, g_peerCarFile, "rb") == 0 && f) {
        CarInfo c{};
        if (fread(&c, sizeof(c), 1, f) == 1 && c.carKey) {
            g_peerCar = c;
            g_havePeerCar = true;
            LOG("Peer car from last session: key %08X custom %s", c.carKey, c.hasCustom ? "yes" : "no");
        }
        fclose(f);
    }
}

static DWORD WINAPI KeepAliveThread(void*);
static volatile LONG g_netGen = 0;   // Net::Restart: the old keep-alive thread sees a newer generation and ends
static bool g_wsaUp = false;         // one WSAStartup of ours at a time (Shutdown may run twice: Stop, then Restart)
static bool InitSocket();

bool Net::Init() {
    if (InitSocket()) return true;
    if (g_sock != INVALID_SOCKET) { closesocket(g_sock); g_sock = INVALID_SOCKET; }   // a failed start keeps no socket
    return false;
}

static bool InitSocket() {
    WSADATA wsa;
    if (!g_wsaUp) {
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { strcpy_s(g_err, "WSAStartup failed"); return false; }
        g_wsaUp = true;
    }

    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_sock == INVALID_SOCKET) { sprintf_s(g_err, "socket() failed: %d", WSAGetLastError()); return false; }

    u_long nb = 1;
    ioctlsocket(g_sock, FIONBIO, &nb);
    // more players' traffic at a low frame rate overflows the default 64 KB and drops packets
    int sockBuf = 1 << 20;
    setsockopt(g_sock, SOL_SOCKET, SO_RCVBUF, (const char*)&sockBuf, sizeof(sockBuf));
    setsockopt(g_sock, SOL_SOCKET, SO_SNDBUF, (const char*)&sockBuf, sizeof(sockBuf));

    // Windows: ignore ICMP "port unreachable" resets on UDP so recvfrom doesn't keep failing
    // while the other side isn't running yet.
    #ifndef SIO_UDP_CONNRESET
    #define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
    #endif
    BOOL bNewBehavior = FALSE; DWORD ret = 0;
    WSAIoctl(g_sock, SIO_UDP_CONNRESET, &bNewBehavior, sizeof(bNewBehavior), nullptr, 0, &ret, nullptr, nullptr);

    // Both sides bind the same fixed port. Sending first from that port makes each side's
    // firewall treat the other side's packets as replies, so no inbound rule is needed on a LAN.
    sockaddr_in local{};
    local.sin_family = AF_INET;
#ifdef MWT_TESTS
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // tests talk to themselves: no firewall prompt
#else
    local.sin_addr.s_addr = htonl(INADDR_ANY);
#endif
    local.sin_port = htons((u_short)g_cfg.port);
    if (bind(g_sock, (sockaddr*)&local, sizeof(local)) != 0) {
        int e = WSAGetLastError();
        if (g_cfg.isHost) {
            sprintf_s(g_err, "bind(port %d) failed: %d", g_cfg.port, e);
            LOG("%s", g_err);
            return false;
        }
        LOG("Client: port %d busy (%d), using a random port", g_cfg.port, e); // e.g. host on same PC
        local.sin_port = 0;
        if (bind(g_sock, (sockaddr*)&local, sizeof(local)) != 0) {
            sprintf_s(g_err, "bind failed: %d", WSAGetLastError());
            LOG("%s", g_err);
            return false;
        }
    }

    if (!g_cfg.isHost) {
        if (!Resolve(g_cfg.peerIp, g_peer)) {
            sprintf_s(g_err, "can't resolve HostIP '%s'", g_cfg.peerIp.c_str());
            LOG("%s", g_err);
            return false;
        }
        g_havePeer = true;
        LOG("Client: will connect to %s", AddrToStr(g_peer).c_str());
    } else {
        LOG("Host: listening on UDP port %d", g_cfg.port);
        if (!g_cfg.clientIp.empty()) {
            if (Resolve(g_cfg.clientIp, g_peer)) {
                g_havePeer = true;
                LOG("Host: also calling client at %s", AddrToStr(g_peer).c_str());
            } else {
                LOG("Host: can't resolve ClientIP '%s' (ignored)", g_cfg.clientIp.c_str());
            }
        }
    }
    LONG gen = InterlockedIncrement(&g_netGen);
#ifdef MWT_DEVTOOLS
    NetSimOnInit();
#endif
    if (HANDLE th = CreateThread(nullptr, 0, KeepAliveThread, (void*)(intptr_t)gen, 0, nullptr)) CloseHandle(th);
    return true;
}

void Net::SendBye() {
    if (g_byeSent || !SockReady()) return;
    g_byeSent = true;
    PacketHeader bye{};
    FillHeader(bye, PKT_BYE);
    for (int i = 0; i < 3; ++i) SendRaw(&bye, sizeof(bye));
    g_leaving = true;
    LOG("Sent bye to peer");
}

void Net::Shutdown() {
    if (g_sock != INVALID_SOCKET) {
        PacketHeader bye{};
        FillHeader(bye, PKT_BYE);
        SendRaw(&bye, sizeof(bye));
        closesocket(g_sock);
        g_sock = INVALID_SOCKET;
    }
    if (g_wsaUp) { WSACleanup(); g_wsaUp = false; }
}

void Net::Poll() {
    if (g_sock == INVALID_SOCKET) return;
    // we were stalled ourselves (Poll runs before Tick): the queued packets must not find the peers timed out
    uint32_t now = Tick32();
    g_pollAfterStall = g_lastTickCall && now - g_lastTickCall > 250;
    if (g_lastTickCall && now - g_lastTickCall > 2000) {
        g_stats.lastRecvTick = now;
        for (auto& r : g_rem) if (r.used) r.lastRecvTick = now;
    }
    char buf[1500];
    for (int i = 0; i < 1024; ++i) {
        sockaddr_in from{}; int fromLen = sizeof(from);
        int r = recvfrom(g_sock, buf, sizeof(buf), 0, (sockaddr*)&from, &fromLen);
        if (r <= 0) break;
#ifdef MWT_DEVTOOLS
        if (NetSimTakeIncoming(buf, r, from)) continue;
#endif
        Handle(buf, r, from);
    }
#ifdef MWT_DEVTOOLS
    NetSimFlushOutgoing();
    NetSimDeliverIncoming();
#endif
    g_pollAfterStall = false;
}

// While the game is paused (alt-tab, world map, loading) its frame loop stops and so does Net::Tick.
// This thread keeps pinging the peer meanwhile so neither side times out.
static DWORD WINAPI KeepAliveThread(void* arg) {
    const LONG gen = (LONG)(intptr_t)arg;
    for (;;) {
        Sleep(500);
        if (g_netGen != gen) return 0;                 // Net::Restart started a newer one
        SOCKET s = g_sock;
        if (s == INVALID_SOCKET) return 0;
        uint32_t last = g_lastTickCall;
        if (!last || !g_stats.connected || g_leaving || Tick32() - last < 1000) continue;
        PingPacket p{};
        p.h.magic = COOP_MAGIC; p.h.version = WIRE_VERSION; p.h.type = (uint16_t)PKT_PING;
        p.h.seq = 0; p.h.timeMs = NowMs32();
#ifdef MWT_DEVTOOLS
        (void)s;
        SendRaw(&p, sizeof(p));
        NetSimFlushOutgoing();
#else
        sendto(s, (const char*)&p, sizeof(p), 0, (sockaddr*)&g_peer, sizeof(g_peer));
        if (g_cfg.isHost)
            for (int k = 2; k < MAX_PLAYERS; ++k) {
                if (!g_rem[k].used) continue;
                sockaddr_in a = g_rem[k].addr;
                sendto(s, (const char*)&p, sizeof(p), 0, (sockaddr*)&a, sizeof(a));
            }
#endif
    }
}

void Net::Tick() {
    if (!SockReady()) return;
#ifdef MWT_DEVTOOLS
    NetSimFlushOutgoing();
    NetSimDeliverIncoming();
#endif
    uint32_t now = Tick32();
    // we were stalled ourselves: the peer's packets are still queued, don't count that as silence
    if (g_lastTickCall && now - g_lastTickCall > 2000) {
        g_stats.lastRecvTick = now;
        for (auto& r : g_rem) if (r.used) r.lastRecvTick = now;
    }
    g_lastTickCall = now;

    if (g_stats.connected && now - g_stats.lastRecvTick > TIMEOUT_MS) PrimaryTimedOut();
    for (int k = 1; k < MAX_PLAYERS; ++k) {
        Remote& r = g_rem[k];
        if (!r.used || now - r.lastRecvTick <= (g_cfg.isHost ? TIMEOUT_MS : 4 * TIMEOUT_MS)) continue;
        LOG("Net: player %d (%s) timed out", k, r.name.c_str());
        if (g_cfg.isHost && k >= 2) { RelayBye(k); if (!NameInOtherSlot(k, r.name)) g_slotMem.Remember(k, r.name.c_str(), now); }
        r = Remote{};
    }
    // client: the host went away - the players it relayed went with it
    if (!g_cfg.isHost && !g_stats.connected)
        for (auto& r : g_rem) if (r.used) { LOG("Net: player %s gone with the host", r.name.c_str()); r = Remote{}; }
    // Car info is small and important: resend every 2 s (UDP may drop it).
    if (g_stats.connected && g_haveLocalCar && now - g_lastCarSend > 2000) SendCar();
    // Client always says hello; host does too while it has a ClientIP but no connection yet.
    bool sayHello = !g_cfg.isHost || (!g_stats.connected && g_havePeer);
    if (sayHello && now - g_lastHello > (g_stats.connected ? 3000u : 1000u)) {
        g_lastHello = now;
        SendHello();
    }
    if (g_stats.connected && now - g_lastPing > 1000) {
        g_lastPing = now;
        PingPacket p{};
        FillHeader(p.h, PKT_PING);
        SendRaw(&p, sizeof(p));
    }
}

void Net::SendState(const CarState& s) {
    if (!g_stats.connected && g_cfg.isHost) return; // host has nobody to send to yet
    StatePacket p{};
    FillHeader(p.h, PKT_STATE);
    p.s = s;
    SendRaw(&p, sizeof(p));
}

void Net::SetLocalCar(const CarInfo& c) {
    bool changed = !g_haveLocalCar || c.carKey != g_localCar.carKey || c.customHash != g_localCar.customHash;
    g_localCar = c;
    g_haveLocalCar = c.carKey != 0;
    if (changed && g_haveLocalCar) {
        LOG("Local car: key %08X custom %s (hash %08X)", c.carKey, c.hasCustom ? "yes" : "no", c.customHash);
        if (g_stats.connected) SendCar();
    }
}

void (*Net::OnTraffic)(const TrafficEntry*, int, double) = nullptr;
void (*Net::OnTrailers)(const TrailerEntry*, int, double) = nullptr;
double (*Net::LocalClockMs)() = &Net::NowMs;
void (*Net::OnEvent)(uint32_t, const char*) = nullptr;
void (*Net::OnRoster)(const RosterPacket&) = nullptr;
void (*Net::OnRacerName)(uint16_t, const char*) = nullptr;
void (*Net::OnRoadblock)(const Roadblock::Desc&, int, bool) = nullptr;
void (*Net::OnRestart)(uint32_t, uint32_t) = nullptr;
void (*Net::OnNisSkip)(uint32_t) = nullptr;

void Net::SendNisSkip(uint32_t sceneHash) {
    if (!g_stats.connected) return;
    EventPacket p{};
    FillHeader(p.h, PKT_NISSKIP);
    p.eventHash = sceneHash;
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}

void (*Net::OnRaceProg)(const RaceProgEntry*, int) = nullptr;
void Net::SendRaceProg(const RaceProgEntry* e, int count) {
    if (!g_stats.connected || count <= 0) return;
    if (count > MAX_RACEPROG) count = MAX_RACEPROG;
    RaceProgPacket p{};
    FillHeader(p.h, PKT_RACEPROG);
    p.count = (uint8_t)count;
    memcpy(p.e, e, count * sizeof(RaceProgEntry));
    SendRaw(&p, (int)(offsetof(RaceProgPacket, e) + count * sizeof(RaceProgEntry)));
}
void (*Net::OnFollow)(const float*, const float*, const float*, const float*) = nullptr;
void Net::SendFollow(const float* pos, const float* fwd, const float* right, const float* quat) {
    if (!g_stats.connected) return;
    static uint32_t seq = GetTickCount();       // differs after a relaunch (the other side keeps the last one it saw)
    FollowPacket p{};
    FillHeader(p.h, PKT_FOLLOW);
    p.seq = ++seq;
    memcpy(p.pos, pos, 12); memcpy(p.fwd, fwd, 12); memcpy(p.right, right, 12); memcpy(p.quat, quat, 16);
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}

void Net::SendWeather(float rain, float cloud) {
    if (!g_stats.connected) return;
    WeatherPacket p{};
    FillHeader(p.h, PKT_WEATHER);
    p.rain = rain; p.cloud = cloud;
    SendRaw(&p, sizeof(p));
}
void Net::SendGridSlot(uint32_t eventHash, const float* pos, bool fromRacer) {
    if (!g_stats.connected || !eventHash || !pos) return;
    GridSlotPacket p{};
    FillHeader(p.h, PKT_GRIDSLOT);
    p.eventHash = eventHash; memcpy(p.pos, pos, sizeof(p.pos)); p.fromRacer = fromRacer ? 1 : 0;
    SendRaw(&p, sizeof(p));
}
void Net::SendGridSlotTo(int slot, uint32_t eventHash, const float* pos) {
    if (!g_cfg.isHost || !eventHash || !pos || slot < 2 || slot >= MAX_PLAYERS || !g_rem[slot].used) return;
    GridSlotPacket p{};
    FillHeader(p.h, PKT_GRIDSLOT);
    p.eventHash = eventHash; memcpy(p.pos, pos, sizeof(p.pos)); p.fromRacer = 0;
    SendTo(g_rem[slot].addr, &p, sizeof(p));
}
bool Net::PeerGridSlot(uint32_t eventHash, float* pos, bool* fromRacer) {
    if (!g_stats.connected || !g_gridSlotTick || !eventHash || eventHash != g_gridSlotEvent ||
        Tick32() - g_gridSlotTick > 180000) return false;
    if (pos) memcpy(pos, g_gridSlot, sizeof(g_gridSlot));
    if (fromRacer) *fromRacer = g_gridSlotRacer;
    return true;
}
void Net::SendRoadblock(const Roadblock::Desc& d, bool alive, bool ownerDodged) {
    if (!g_stats.connected || !d.id) return;
    RoadblockPacket p{};
    FillHeader(p.h, PKT_ROADBLOCK);
    p.alive = alive ? RB_MSG_ALIVE : RB_MSG_REMOVED;
    p.ownerDodged = alive && ownerDodged ? 1 : 0;
    p.d = d;
    SendRaw(&p, sizeof(p));
}
void Net::SendRoadblockDodged(const Roadblock::Desc& d) {
    if (!g_stats.connected || !d.id) return;
    for (int i = 0; i < 3; ++i) {          // UDP: a few copies (the owner acts on the first)
        RoadblockPacket p{};
        FillHeader(p.h, PKT_ROADBLOCK);
        p.alive = RB_MSG_DODGED;
        p.d = d;
        SendRaw(&p, sizeof(p));
    }
}
bool Net::PeerWeather(float& rain, float& cloud) {
    if (!g_stats.connected || !g_peerWeatherTick || Tick32() - g_peerWeatherTick > 3000) return false;
    rain = g_peerRain; cloud = g_peerCloud;
    return true;
}

void Net::SendRestart(uint32_t eventHash, uint32_t seq) {
    if (!g_stats.connected) return;
    EventPacket p{};
    FillHeader(p.h, PKT_RESTART);
    p.eventHash = eventHash; memcpy(p.eventId, &seq, 4);   // sequence number in the (otherwise unused) id field
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}

void Net::SendRacerName(uint16_t id, const char* name) {
    if (!g_stats.connected) return;
    RacerNamePacket p{};
    FillHeader(p.h, PKT_RACERNAME);
    p.id = id;
    NetUtil::CopyHudName(p.name, name);       // the HUD standings copy names into 16-byte slots
    SendRaw(&p, sizeof(p));
}

void Net::SendRoster(const RosterPacket& in) {
    if (!g_stats.connected) return;
    RosterPacket p = in;
    FillHeader(p.h, PKT_ROSTER);
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}

void Net::SendEvent(uint32_t eventHash, const char* eventId, int context) {
    if (!g_stats.connected) return;
    EventPacket p{};
    FillHeader(p.h, PKT_EVENT);
    p.eventHash = eventHash;
    strncpy_s(p.eventId, sizeof(p.eventId) - 3, eventId ? eventId : "", _TRUNCATE);   // [37], [38] and [39] stay free
    p.eventId[39] = (char)JoinUtil::ContextToWire(context);
    int players = g_eventPlayers.Get(eventHash, Tick32());
    if (players < 0) { players = PlayerCount() - 1; g_eventPlayers.Set(eventHash, players, Tick32()); }
    p.eventId[38] = (char)NetUtil::EventPlayersToWire(players);
    p.eventId[37] = (char)NetUtil::EventPlayersToWire(g_eventMoreAi.Get(eventHash, Tick32()));   // (0: not decided)
    if (g_qr.ForSend(eventHash, context, p.quickRace + 1)) p.quickRace[0] = 1;
    // our car first, then its name in the invitation: the other game builds our racer only once it has this car
    // (it had built it from the last car it saw - a quick race pick made in the menu came too late)
    if (g_haveLocalCar) {
        if (Tick32() - g_lastCarSend > 1000) SendCar();   // (the invitation repeats every 1.5 s: not with every copy)
        p.carKey = g_localCar.carKey; p.carHash = g_localCar.customHash;
    }
    if (p.quickRace[0] == 1) g_qrCars.ForSend(eventHash, p.qrCarFor);
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));   // important + tiny: send 3 copies (UDP)
}
bool Net::EventCarArrived(uint32_t eventHash) {
    for (const EventCar& c : g_eventCars)
        if (c.event == eventHash)
            return !c.key || (g_havePeerCar && g_peerCar.carKey == c.key && g_peerCar.customHash == c.hash);
    return true;
}
void Net::SetOwnQuickRace(uint32_t eventHash, const uint8_t* settings) { if (settings) g_qr.SetOwn(eventHash, settings); else g_qr.ClearOwn(); }
bool Net::ReceivedQuickRace(uint32_t eventHash, uint8_t* out) { return g_qr.ForJoin(eventHash, out); }
int Net::EventPlayers(uint32_t eventHash) { return g_eventPlayers.Get(eventHash, Tick32()); }
void Net::SetEventPlayers(uint32_t eventHash, int n) { g_eventPlayers.Set(eventHash, n, Tick32()); }
int Net::EventMoreAi(uint32_t eventHash) { return g_eventMoreAi.Get(eventHash, Tick32()); }
void Net::SetEventMoreAi(uint32_t eventHash, int on) { g_eventMoreAi.Set(eventHash, on, Tick32()); }
int Net::LastEventContext() { return g_lastEventContext; }
int Net::LastEventFrom() { return g_lastEventFrom; }
int Net::LastRosterFrom() { return g_lastRosterFrom; }

// Clock mapping (our ms - peer ms). The raw estimate (fastest packet in the last ~0.5 s) jumps by a
// few ms whenever that packet ages out, which would make remote cars jump. So we glide the estimate
// towards the raw value by at most 2 ms per second, and only snap on big changes (peer restarted).
static double g_offsetEst = 0, g_offsetAt = 0;
static bool   g_haveOffset = false;
double Net::PeerClockOffsetMs() {
    if (g_ringCount == 0) return g_haveOffset ? g_offsetEst : 0.0;
    double raw = 1e300;
    for (int i = 0; i < g_ringCount; ++i) {
        const TimedSnap& t = g_ring[(g_ringHead + 32 - 1 - i) % 32];
        raw = (std::min)(raw, t.recvMs - t.sendMs);
    }
    double now = Net::LocalClockMs();
    if (!g_haveOffset || fabs(raw - g_offsetEst) > 50.0) {
        g_offsetEst = raw; g_haveOffset = true;
    } else {
        double el = now - g_offsetAt;
        if (el < 0) el = 0;
        double maxStep = el * 0.002;                     // 2 ms per second
        double d = raw - g_offsetEst;
        if (d > maxStep) d = maxStep; else if (d < -maxStep) d = -maxStep;
        g_offsetEst += d;
    }
    g_offsetAt = now;
    return g_offsetEst;
}

void Net::SendTraffic(const TrafficEntry* e, int count, float simTime) {
    if (!g_stats.connected) return;
    TrafficPacket p{};
    FillHeader(p.h, PKT_TRAFFIC);
    if (count > MAX_TRAFFIC_PER_PACKET) count = MAX_TRAFFIC_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count;
    p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrafficEntry));
    SendRaw(&p, (int)(offsetof(TrafficPacket, e) + count * sizeof(TrafficEntry)));
}

void Net::SendTrailers(const TrailerEntry* e, int count, float simTime) {
    if (!g_stats.connected) return;
    TrailerPacket p{};
    FillHeader(p.h, PKT_TRAILER);
    if (count > MAX_TRAILERS_PER_PACKET) count = MAX_TRAILERS_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count;
    p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrailerEntry));
    SendRaw(&p, (int)(offsetof(TrailerPacket, e) + count * sizeof(TrailerEntry)));
}

double Net::NowMs() {
    static LARGE_INTEGER f{};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

using NetUtil::Lerp3;
using NetUtil::NlerpQ;

static bool SampleRing(const TimedSnap* ring, int head, int count, double offsetMs, double delayMs, CarState& out, double* extrapolatedMs);
bool Net::SampleRemote(double delayMs, CarState& out, double* extrapolatedMs) {
    if (g_ringCount == 0) return false;
    return SampleRing(g_ring, g_ringHead, g_ringCount, Net::PeerClockOffsetMs(), delayMs, out, extrapolatedMs);
}
static bool SampleRing(const TimedSnap* ring, int head, int count, double offsetMs, double delayMs, CarState& out, double* extrapolatedMs) {
    double target = Net::LocalClockMs() - offsetMs - delayMs; // in sender sim time
    // newest first
    const TimedSnap* newer = nullptr; const TimedSnap* older = nullptr;
    for (int i = 0; i < count; ++i) {
        const TimedSnap& t = ring[(head + 32 - 1 - i) % 32];
        if (t.sendMs >= target) newer = &t;
        else { older = &t; break; }
    }
    if (extrapolatedMs) *extrapolatedMs = 0;
    if (older && newer && newer->sendMs > older->sendMs) {
        double span = newer->sendMs - older->sendMs;
        float u = (float)((target - older->sendMs) / span);
        float dt = (float)(span / 1000.0);
        // cubic Hermite on position with velocities as tangents
        out = newer->s;
        for (int i = 0; i < 3; ++i)
            out.pos[i] = NetUtil::Hermite(older->s.pos[i], older->s.linVel[i], newer->s.pos[i], newer->s.linVel[i], dt, u);
        Lerp3(older->s.linVel, newer->s.linVel, u, out.linVel);
        Lerp3(older->s.angVel, newer->s.angVel, u, out.angVel);
        NlerpQ(older->s.rot, newer->s.rot, u, out.rot);
        out.speedMps = older->s.speedMps + (newer->s.speedMps - older->s.speedMps) * u;
        return true;
    }
    // Only newer samples (target before history) or only older ones (late packets): use the newest,
    // extrapolated by velocity for at most 250 ms.
    const TimedSnap& n = ring[(head + 31) % 32];
    out = n.s;
    double ex = target - n.sendMs;
    if (ex > 0) {
        if (ex > 250) ex = 250;
        float e = (float)(ex / 1000.0);
        for (int i = 0; i < 3; ++i) out.pos[i] += out.linVel[i] * e;
        if (extrapolatedMs) *extrapolatedMs = ex;
    }
    return true;
}

bool Net::RemoteRacePctNow(double aheadMs, float& pct) {
    if (g_ringCount == 0) return false;
    const TimedSnap& n = g_ring[(g_ringHead + 31) % 32];
    // the rate over ~150 ms (one frame apart the % barely moves and the rate would be noisy)
    const TimedSnap* o = nullptr;
    for (int i = 1; i < g_ringCount; ++i) {
        const TimedSnap& t = g_ring[(g_ringHead + 32 - 1 - i) % 32];
        if (t.sendMs >= n.sendMs) break;                         // history from before a reload
        o = &t;
        if (n.sendMs - t.sendMs >= 150.0) break;
    }
    double now = Net::LocalClockMs() - Net::PeerClockOffsetMs() + aheadMs;   // in sender time
    pct = o ? NetUtil::RacePctAt(o->s.racePct, o->sendMs, n.s.racePct, n.sendMs, now)
            : NetUtil::RacePctAt(n.s.racePct, n.sendMs, n.s.racePct, n.sendMs, now);
    return true;
}

// a quick race pick stands in for a player's car until their own report names that car (or another car
// since the pick, or any car while they drive in the race: QrCars::OverrideEnds)
static const CarInfo* RealCar(int slot) {
    if (slot == Net::PrimarySlot()) return g_havePeerCar ? &g_peerCar : nullptr;
    return (slot >= 0 && slot < MAX_PLAYERS && g_rem[slot].haveCar) ? &g_rem[slot].car : nullptr;
}
static const CarInfo* WithOverride(int slot, const CarInfo* real) {
    if (slot < 0 || slot >= MAX_PLAYERS || !g_carOverride[slot]) return real;
    const Net::Snapshot& s = slot == Net::PrimarySlot() ? Net::Latest() : Net::ExtraLatest(slot);
    bool inRace = s.valid && s.s.gameFlowState == 6 && s.s.inRace && s.s.hasCar;
    if (QrCars::OverrideEnds(g_carOverride[slot], real ? real->carKey : 0, g_overrideFrom[slot], inRace)) {
        LOG("Net: quick race car of player %d: their own report %08X from now on (the pick was %08X)", slot, real->carKey, g_carOverride[slot]);
        g_carOverride[slot] = 0; return real;
    }
    return &g_overrideInfo[slot];
}
const CarInfo* Net::PeerCar() { return WithOverride(Net::PrimarySlot(), RealCar(Net::PrimarySlot())); }
void Net::SetOwnQrCars(uint32_t eventHash, const uint32_t* keys) { g_qrCars.SetOwn(eventHash, keys); }
uint32_t Net::QrCarFor(uint32_t eventHash, int slot) { return g_qrCars.ForJoin(eventHash, slot); }
void Net::SetCarOverride(int slot, uint32_t key) {
    if (slot < 0 || slot >= MAX_PLAYERS) return;
    g_carOverride[slot] = key;
    const CarInfo* real = RealCar(slot);
    g_overrideFrom[slot] = real ? real->carKey : 0;
    g_overrideInfo[slot] = CarInfo{};
    g_overrideInfo[slot].carKey = key;
}
void Net::ClearCarOverrides() { for (uint32_t& k : g_carOverride) k = 0; }

// ---- more than two players ----
int  Net::SelfSlot() { return g_cfg.isHost ? 0 : g_selfSlot; }
int  Net::PrimarySlot() { return g_cfg.isHost ? 1 : 0; }
int  Net::MaxPlayers() { return g_cfg.isHost ? g_cfg.maxPlayers : g_hostMaxPlayers; }
int  Net::PlayerCount() {
    int n = 1 + (g_stats.connected ? 1 : 0);
    for (int k = 1; k < MAX_PLAYERS; ++k) if (Net::ExtraConnected(k)) ++n;
    return n;
}
static bool ExtraSlot(int k) { return k >= 1 && k < MAX_PLAYERS && k != Net::PrimarySlot() && k != Net::SelfSlot(); }
bool Net::ExtraConnected(int k) { return ExtraSlot(k) && g_rem[k].used; }
uint32_t Net::SlotSince(int k) {
    if (k == Net::PrimarySlot()) return g_stats.connected ? g_stats.connectedTick : 0;
    return Net::ExtraConnected(k) ? g_rem[k].connectedTick : 0;
}
bool Net::ExtraBecamePrimary(int k) { return k >= 0 && k < MAX_PLAYERS && g_becamePrimary[k] && Tick32() - g_becamePrimaryAt[k] < 2000; }
const char* Net::ExtraName(int k) { return Net::ExtraConnected(k) ? g_rem[k].name.c_str() : ""; }
int Net::ExtraPingMs(int k) { return Net::ExtraConnected(k) ? g_rem[k].pingMs : -1; }
const CarInfo* Net::ExtraCar(int k) { return Net::ExtraConnected(k) ? WithOverride(k, g_rem[k].haveCar ? &g_rem[k].car : nullptr) : nullptr; }
const Net::Snapshot& Net::ExtraLatest(int k) {
    static const Net::Snapshot none{};
    return Net::ExtraConnected(k) ? g_rem[k].latest : none;
}
bool Net::SampleExtra(int k, double delayMs, CarState& out, double* extrapolatedMs) {
    if (!Net::ExtraConnected(k) || g_rem[k].count == 0) return false;
    Remote& r = g_rem[k];
    // the same clock mapping as the partner's (PeerClockOffsetMs), kept per player
    double raw = 1e300;
    for (int i = 0; i < r.count; ++i) { const TimedSnap& t = r.ring[(r.head + 31 - i) % 32]; raw = (std::min)(raw, t.recvMs - t.sendMs); }
    double now = Net::LocalClockMs();
    if (!r.haveOff || fabs(raw - r.offEst) > 50.0) { r.offEst = raw; r.haveOff = true; }
    else {
        double el = now - r.offAt; if (el < 0) el = 0;
        double maxStep = el * 0.002, d = raw - r.offEst;
        if (d > maxStep) d = maxStep; else if (d < -maxStep) d = -maxStep;
        r.offEst += d;
    }
    r.offAt = now;
    return SampleRing(r.ring, r.head, r.count, r.offEst, delayMs, out, extrapolatedMs);
}
void Net::SendTrafficTo(int k, const TrafficEntry* e, int count, float simTime) {
    if (!g_cfg.isHost || k < 2 || k >= MAX_PLAYERS || !g_rem[k].used) return;
    TrafficPacket p{};
    FillHeader(p.h, PKT_TRAFFIC);
    if (count > MAX_TRAFFIC_PER_PACKET) count = MAX_TRAFFIC_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count; p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrafficEntry));
    SendTo(g_rem[k].addr, &p, (int)(offsetof(TrafficPacket, e) + count * sizeof(TrafficEntry)));
}
void Net::SendBubble(int k, int source, uint16_t members) {
    if (k < 0 || k >= MAX_PLAYERS || source < 0 || source >= MAX_PLAYERS) return;
    BubblePacket p{};
    FillHeader(p.h, PKT_BUBBLE);
    p.source = (uint8_t)source; p.members = members;
    if (!g_cfg.isHost) { if (g_havePeer && g_stats.connected) SendTo(g_peer, &p, sizeof(p)); return; }   // client: "I do bubbles"
    if (k == 1) { if (g_havePeer && g_stats.connected) SendTo(g_peer, &p, sizeof(p)); }
    else if (k >= 2 && g_rem[k].used) SendTo(g_rem[k].addr, &p, sizeof(p));
}
bool Net::BubbleCapable(int k) {
    if (!g_cfg.isHost || k < 1 || k >= MAX_PLAYERS || !g_bubbleAckTick[k]) return false;
    if (k == 1 ? !g_stats.connected : !g_rem[k].used) return false;
    return Tick32() - g_bubbleAckTick[k] < 10000;   // (a client's world load stops its acks for seconds)
}
int Net::BubbleSource() { return (!g_cfg.isHost && BubbleFresh()) ? g_bubbleSrc : -1; }
uint16_t Net::BubbleMembers() { return (!g_cfg.isHost && BubbleFresh()) ? g_bubbleMembers : 0; }
int Net::TrafficFrom() { return g_trafficFrom; }
int Net::PacketFrom() { return PacketSlot(); }
const char* Net::SlotName(int k) { return k == Net::PrimarySlot() ? g_stats.peerName.c_str() : Net::ExtraName(k); }
bool Net::ExtraClockOffsetMs(int k, double& out) {
    if (!Net::ExtraConnected(k) || g_rem[k].count == 0) return false;
    const Remote& r = g_rem[k];
    double raw = 1e300;
    for (int i = 0; i < r.count; ++i) { const TimedSnap& t = r.ring[(r.head + 31 - i) % 32]; raw = (std::min)(raw, t.recvMs - t.sendMs); }
    out = (r.haveOff && fabs(raw - r.offEst) <= 50.0) ? r.offEst : raw;   // (a world reload restarts its clock: as SampleExtra)
    return true;
}
static void SendVia(int k, const void* inner, int n) {
    if (g_cfg.isHost || k < 1 || k >= MAX_PLAYERS || k == g_selfSlot || !g_stats.connected || !g_havePeer || n > 1400) return;
    char buf[sizeof(FwdPacket) + 1400];
    FwdPacket f{};
    FillHeader(f.h, PKT_XFWD);
    f.to = (uint8_t)k;
    memcpy(buf, &f, sizeof(f)); memcpy(buf + sizeof(f), inner, n);
    SendTo(g_peer, buf, (int)sizeof(f) + n);
}
void Net::SendTrafficVia(int k, const TrafficEntry* e, int count, float simTime) {
    TrafficPacket p{};
    FillHeader(p.h, PKT_TRAFFIC);
    if (count > MAX_TRAFFIC_PER_PACKET) count = MAX_TRAFFIC_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count; p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrafficEntry));
    SendVia(k, &p, (int)(offsetof(TrafficPacket, e) + count * sizeof(TrafficEntry)));
}
void Net::SendTrailersVia(int k, const TrailerEntry* e, int count, float simTime) {
    TrailerPacket p{};
    FillHeader(p.h, PKT_TRAILER);
    if (count > MAX_TRAILERS_PER_PACKET) count = MAX_TRAILERS_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count; p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrailerEntry));
    SendVia(k, &p, (int)(offsetof(TrailerPacket, e) + count * sizeof(TrailerEntry)));
}
void Net::SendTrailersTo(int k, const TrailerEntry* e, int count, float simTime) {
    if (!g_cfg.isHost || k < 2 || k >= MAX_PLAYERS || !g_rem[k].used) return;
    TrailerPacket p{};
    FillHeader(p.h, PKT_TRAILER);
    if (count > MAX_TRAILERS_PER_PACKET) count = MAX_TRAILERS_PER_PACKET;
    if (count < 0 || !e) count = 0;
    p.count = (uint8_t)count; p.simTime = simTime;
    memcpy(p.e, e, count * sizeof(TrailerEntry));
    SendTo(g_rem[k].addr, &p, (int)(offsetof(TrailerPacket, e) + count * sizeof(TrailerEntry)));
}

const Net::Snapshot& Net::Latest() { return g_latest; }
const Net::Snapshot& Net::Previous() { return g_prev; }
const NetStats& Net::Stats() { return g_stats; }
const char* Net::LastError() { return g_err; }
// the warning stays while the other version keeps trying (its game still runs), and goes when it quits
const char* Net::VersionMismatch() {
    if (g_verWarn[0] && Tick32() - g_verWarnAt > TIMEOUT_MS) { LOG("Net: the other version stopped trying - warning off"); ClearVersionWarning(); }
    return g_verWarn;
}

bool Net::PeerSaidBye() { return g_peerSaidBye; }

// The settings changed in the game (Together page): leave the current connection (the peer gets a bye) and
// start again with the new mode / address / port / name. Callbacks, our car and the data dir are kept.
bool Net::Restart() {
    Stop();
    LOG("Net: restarting with the new settings (%s, port %d)", g_cfg.isHost ? "host" : "client", g_cfg.port);
    return Init();
}

// Close the socket and forget the connection, as if every peer had left (Stop Host / Disconnect, and Restart).
void Net::Stop() {
    Shutdown();
    g_peer = sockaddr_in{};
    g_havePeer = false;
    g_lastHello = g_lastPing = 0;
    g_lastStateSeq = 0;
    ResetPeerSessionState();
    g_stats = NetStats{};
    g_latest = Net::Snapshot{}; g_prev = Net::Snapshot{};
    g_err[0] = 0; g_verWarn[0] = 0;
    g_peerCar = CarInfo{}; g_havePeerCar = false;
    g_ringHead = g_ringCount = 0;
    g_lastCarSend = 0;
    g_peerSaidBye = g_leaving = g_byeSent = g_byeRecent = false;
    g_byeAt = 0;
    g_lastTickCall = 0;
    g_offsetEst = g_offsetAt = 0;
    g_haveOffset = false;
    ResetRemotes();
    g_peerInstId = 0;
    g_pollAfterStall = false;
}

#ifdef MWT_TESTS
// ---------------------------------------------------------------------------------------------
// Test hooks (tests\, built with /DMWT_TESTS; not part of the plugin).
// ---------------------------------------------------------------------------------------------
void Net::Test_Reset() {
    if (g_sock != INVALID_SOCKET) { closesocket(g_sock); g_sock = INVALID_SOCKET; }
    g_peer = sockaddr_in{};
    g_havePeer = false;
    g_seq = 0;
    g_lastHello = g_lastPing = 0;
    g_lastStateSeq = 0;
    ResetPeerSessionState();
    g_stats = NetStats{};
    g_latest = Net::Snapshot{}; g_prev = Net::Snapshot{};
    g_err[0] = 0; g_verWarn[0] = 0; g_verWarnAt = g_verReplyAt = 0;
    g_localCar = CarInfo{}; g_peerCar = CarInfo{};
    for (uint32_t& k : g_carOverride) k = 0;
    g_ringHead = g_ringCount = 0;
    g_peerCarFile[0] = 0;
    g_haveLocalCar = g_havePeerCar = false;
    g_lastCarSend = 0;
    g_peerSaidBye = g_leaving = g_byeSent = g_byeRecent = false;
    g_byeAt = 0;
    g_lastTickCall = 0;
    g_offsetEst = g_offsetAt = 0;
    g_haveOffset = false;
    g_testTickOn = false; g_testTick = 0;
    g_testCapture = nullptr; g_testCaptureTo = nullptr;
    ResetRemotes();
    Net::OnTraffic = nullptr; Net::OnTrailers = nullptr; Net::OnEvent = nullptr; Net::OnRoster = nullptr;
    Net::OnRacerName = nullptr; Net::OnRestart = nullptr; Net::OnNisSkip = nullptr; Net::OnRoadblock = nullptr;
    Net::OnFollow = nullptr; Net::OnBreaker = nullptr; Net::OnRacerDrop = nullptr; Net::OnCribStats = nullptr;
    Net::OnTires = nullptr;
    g_extraFrom = g_relayFrom = 0;
    g_gridSlotEvent = g_gridSlotTick = 0; memset(g_gridSlot, 0, sizeof(g_gridSlot)); g_gridSlotRacer = false;
    Net::LocalClockMs = &Net::NowMs;
}

void Net::Test_HandlePacket(const void* buf, int len, uint32_t fromIp, uint16_t fromPort) {
    sockaddr_in from{};
    from.sin_family = AF_INET;
    from.sin_addr.s_addr = htonl(fromIp);
    from.sin_port = htons(fromPort);
    Handle((const char*)buf, len, from);
}

void Net::Test_SetTick(bool on, uint32_t ms) { g_testTickOn = on; g_testTick = ms; }
void Net::Test_SetCapture(void (*fn)(const void*, int)) { g_testCapture = fn; }
void Net::Test_SetCaptureTo(void (*fn)(uint32_t, uint16_t, const void*, int)) { g_testCaptureTo = fn; }

void Net::Test_SetPeer(uint32_t ip, uint16_t port) {
    g_peer = sockaddr_in{};
    g_peer.sin_family = AF_INET;
    g_peer.sin_addr.s_addr = htonl(ip);
    g_peer.sin_port = htons(port);
    g_havePeer = true;
}

Net::TestState Net::Test_GetState() {
    TestState t{};
    t.havePeer = g_havePeer;
    t.peerIp = ntohl(g_peer.sin_addr.s_addr);
    t.peerPort = ntohs(g_peer.sin_port);
    t.lastStateSeq = g_lastStateSeq;
    t.ringCount = g_ringCount;
    t.leaving = g_leaving;
    t.socketOpen = g_sock != INVALID_SOCKET;
    return t;
}
#endif

// ---------------------------------------------------------------------------
// Builds up to 1.7.5 kept the client's career save on the host (PKT_FILE ..). This one keeps none, but
// still answers them so they don't wait or resend: a client asking for its save hears "no save", and
// each chunk of a save it sends is acknowledged (and dropped), so it counts as delivered.
// ---------------------------------------------------------------------------
namespace {
    void HandleFilePacket(uint16_t type, const char* buf, int len) {
        if (type == PKT_FILEREQ) {
            PacketHeader p{}; FillHeader(p, PKT_NOFILE);
            for (int i = 0; i < 2; ++i) SendRaw(&p, sizeof(p));
            return;
        }
        if (len < (int)offsetof(FileChunkPacket, data)) return;
        FileAckPacket a{}; FillHeader(a.h, PKT_FILEACK); a.fileHash = ((const FileChunkPacket*)buf)->fileHash;
        SendRaw(&a, sizeof(a));
    }
}
void (*Net::OnHit)(const float*) = nullptr;
void Net::SendHit(const float* dv) {
    if (!g_stats.connected) return;
    static uint32_t seq = GetTickCount();       // differs after a relaunch, so the first hit isn't taken for a repeat
    HitPacket p{};
    FillHeader(p.h, PKT_HIT);
    p.hitSeq = ++seq; memcpy(p.dv, dv, sizeof(p.dv));
    for (int i = 0; i < 2; ++i) SendRaw(&p, sizeof(p));
}

void (*Net::OnHitFrom)(int, const float*) = nullptr;
void Net::SendHitTo(int slot, const float* dv) {
    if (!g_stats.connected || slot <= 0 || slot >= MAX_PLAYERS) return;
    static uint32_t seq = GetTickCount() ^ 0x5A5A0000u;
    if (g_cfg.isHost) {                     // straight to that client: we are its partner (a plain hit)
        if (slot < 2 || !g_rem[slot].used) return;
        HitPacket p{}; FillHeader(p.h, PKT_HIT); p.hitSeq = ++seq; memcpy(p.dv, dv, sizeof(p.dv));
        for (int i = 0; i < 2; ++i) SendTo(g_rem[slot].addr, &p, sizeof(p));
        return;
    }
    XHitPacket p{}; FillHeader(p.hit.h, PKT_XHIT); p.hit.hitSeq = ++seq; memcpy(p.hit.dv, dv, sizeof(p.hit.dv)); p.to = (uint8_t)slot;
    for (int i = 0; i < 2; ++i) SendRaw(&p, sizeof(p));
}

void (*Net::OnCarHit)(uint16_t, const float*) = nullptr;
// client: a car of our bubble's owner (another client) - the host has no such car, it goes on to the owner
static void SendToCarOwner(int owner, const void* p, int n, int copies) {
    for (int i = 0; i < copies; ++i) {
        if (g_cfg.isHost || owner == 0) SendRaw(p, n);
        else SendVia(owner, p, n);
    }
}
static int CarOwner(uint16_t id, int owner) {
    if (g_cfg.isHost) return 0;
    return NetUtil::TrafficIdIsClients(id) ? (owner > 0 ? owner : -1) : 0;
}
void Net::SendCarHit(uint16_t id, const float* dv, int owner) {
    if (!g_stats.connected) return;
    owner = CarOwner(id, owner);
    if (owner < 0) return;
    static uint32_t seq = GetTickCount();
    CarHitPacket p{};
    FillHeader(p.h, PKT_CARHIT);
    p.hitSeq = ++seq; p.id = id; memcpy(p.dv, dv, sizeof(p.dv));
    SendToCarOwner(owner, &p, sizeof(p), 2);
}

void (*Net::OnCarWreck)(uint16_t) = nullptr;
void Net::SendCarWreck(uint16_t id, int owner) {
    if (!g_stats.connected) return;
    owner = CarOwner(id, owner);
    if (owner < 0) return;
    static uint32_t seq = GetTickCount() ^ 0x5A5A0000u;
    CarHitPacket p{};
    FillHeader(p.h, PKT_CARHIT);
    p.hitSeq = ++seq; p.id = id; p.pad = CARHIT_WRECKED;
    SendToCarOwner(owner, &p, sizeof(p), 3);
}

void (*Net::OnCarHold)(const CarHoldPacket&) = nullptr;
void Net::SendCarHold(uint16_t id, bool last, const float* pos, const float* rot, const float* vel, const float* av, int owner) {
    if (!g_stats.connected) return;
    owner = CarOwner(id, owner);
    if (owner < 0) return;
    CarHoldPacket p{};
    FillHeader(p.h, PKT_CARHOLD);
    p.id = id; p.last = last ? 1 : 0;
    memcpy(p.pos, pos, 12); memcpy(p.rot, rot, 16); memcpy(p.linVel, vel, 12); memcpy(p.angVel, av, 12);
    SendToCarOwner(owner, &p, sizeof(p), last ? 2 : 1);
}

void (*Net::OnRacerDrop)(uint32_t, uint16_t) = nullptr;
void Net::SendRacerDrop(uint32_t eventHash, uint16_t slots) {
    if (!g_stats.connected) return;
    RacerDropPacket p{};
    FillHeader(p.h, PKT_RACERDROP);
    p.eventHash = eventHash; p.slots = slots;
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}
void (*Net::OnCribStats)(int, int, int, int) = nullptr;
void Net::SendCribStats(int pct, int bounty, int cash) {
    if (!g_stats.connected || !NetUtil::ValidCribStats(pct, bounty, cash)) return;
    CribStatsPacket p{};
    FillHeader(p.h, PKT_CRIBSTATS);
    p.pct = (uint8_t)pct; p.bounty = bounty; p.cash = cash;
    SendRaw(&p, sizeof(p));
}
void (*Net::OnTires)(int, uint8_t, uint32_t) = nullptr;
void Net::SendTires(uint8_t state, uint32_t stamp) {
    if (!g_stats.connected) return;
    TiresPacket p{};
    FillHeader(p.h, PKT_TIRES);
    p.stamp = stamp; p.state = state;
    SendRaw(&p, sizeof(p));
}
void (*Net::OnBreaker)(const float*, float) = nullptr;
void Net::SendBreaker(const float* pos, float radius) {
    if (!g_stats.connected) return;
    BreakerPacket p{};
    FillHeader(p.h, PKT_BREAKER);
    memcpy(p.pos, pos, 12); p.radius = radius;
    for (int i = 0; i < 3; ++i) SendRaw(&p, sizeof(p));
}

