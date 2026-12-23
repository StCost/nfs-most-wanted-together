#pragma once
#include <cstdint>
#include <string>
#include "roadblockutil.h"

// Wire protocol. Little-endian, both peers are x86 so we send structs raw.
#pragma pack(push, 1)
enum PacketType : uint8_t {
    PKT_HELLO = 1,   // client -> host, host -> client (reply)
    PKT_STATE = 2,   // car state snapshot
    PKT_PING  = 3,
    PKT_PONG  = 4,
    PKT_BYE   = 5,
    PKT_CAR   = 6,   // which car the sender drives: model key + full customization (tuning, parts, paint)
    PKT_TRAFFIC = 7, // host -> client: the host's traffic cars near the client
    PKT_EVENT   = 8, // "I just started this career event" (both directions)
    PKT_ROSTER  = 9, // one AI opponent of the event the sender starts (sent before PKT_EVENT)
    PKT_RACERNAME = 10, // host -> client: display name of a race opponent (by traffic id)
    PKT_RESTART = 11,   // "I restarted the current race" (EventPacket layout)
    PKT_NISSKIP = 12,   // unused: skip votes travel in CarState::nisHash / nisVote
    // 13..16: save sync of builds <= 1.7.5; only answered (net.cpp HandleFilePacket)
    PKT_FILE    = 13,   // one chunk of a save (FileChunkPacket) - acknowledged, dropped
    PKT_FILEACK = 14,   // "I have the whole file with this hash" - our answer to each chunk
    PKT_FILEREQ = 15,   // "send me the save you keep for me" - answered with PKT_NOFILE
    PKT_NOFILE  = 16,
    PKT_HIT     = 17,   // "my car just lost this much velocity hitting yours" (momentum for the car that was hit)
    PKT_CARHIT  = 18,   // "my car hit YOUR traffic car / cop / racer <id> and lost this much velocity"
    PKT_CARPART = 19,   // PKT_CAR in 4 small pieces (some VPNs drop the 436-byte packet)
    PKT_WEATHER = 20,   // host -> client: rain / cloud targets
    // 21: shared milestones of builds before COOP_VERSION 30 (never sent now)
    PKT_FOLLOW  = 22,   // "I was moved to a Blacklist pursuit (milestone / bounty) here - come along"
    PKT_TRAILER = 23,   // the trailers of the trucks in the PKT_TRAFFIC sent just before
    PKT_RACEPROG = 24,  // host -> client: race progress of the host's AI opponents
    // 25: shared pursuit credit of builds before COOP_VERSION 30 (never sent now)
    PKT_GRIDSLOT = 26,  // host -> client: the grid slot the client starts on at this event start
    PKT_ROADBLOCK = 27, // a police roadblock the sender's game built (or removed): its sawhorses / spike strips
    PKT_CARHOLD = 28,   // "my physics moves YOUR car <id> after a hit: it is here now" - the owner follows it
    PKT_BREAKER = 29,   // the sender set off a pursuit breaker here: its map icon goes off for both
    PKT_XHIT    = 30,   // a player hit (HitPacket + target slot) between players other than host + partner, relayed by the host
    PKT_BUBBLE  = 31,   // host -> client: whose traffic it shows (BubblePacket); client -> host: "I do traffic bubbles"
    PKT_XFWD    = 32,   // client -> host: a traffic / trailer packet for another client (FwdPacket + the packet)
    PKT_RACERDROP = 33, // "these AI racer slots got no car here (car memory full)": every game knocks them out
    PKT_TIRES = 35,     // the sender's flat tyres, when they change (grouped: the host relays it)
    PKT_CRIBSTATS = 34, // the sender's career completion / bounty / cash for the others' safehouse panel (grouped: the host relays it)
};

struct PacketHeader {
    uint32_t magic;    // 'MWCO'
    uint16_t version;
    uint8_t  type;     // PacketType
    uint8_t  from;     // the player slot the packet comes from: 0 the host, 1..7 its clients (the host relays
                       // its clients' states / cars / names / byes to the other clients with their slot here)
    uint32_t seq;
    uint32_t timeMs;   // sender's GetTickCount()
};

struct HelloPacket {
    PacketHeader h;
    char name[24];
    uint8_t slot;          // host -> client: the slot the host gave the receiver (1..7); client -> host: its own (0 unknown)
    uint8_t maxPlayers;    // host: the most players it lets in (MaxPlayers), counting itself
    uint8_t pad[2];
    char    modVersion[16]; // the sender's mod version (MWT_VERSION). Never move it, nor the header above: a game
                            // of another version reads it here to say which version the other player has.
};
constexpr int MAX_PLAYERS = 8;   // the host and up to 7 clients
static_assert(Roadblock::MAX_PEER == Roadblock::MAX_PER_SENDER * (MAX_PLAYERS - 1), "room for everyone else's roadblocks");

struct PingPacket {
    PacketHeader h;
    uint32_t echoTimeMs; // for PONG: the PING's timeMs
};

struct CarState {
    int32_t  gameFlowState; // sender's game flow state (6 = in game)
    uint8_t  hasCar;        // 0 if sender is in menus / loading
    uint8_t  pad[3];        // [0] race stage (0 none, 1 loading / intro, 2 on the grid), [1] co-op allowed
                            // (past the prologue; bit 0 - bits 1..5: our rival race open, rivalgateutil.h),
                            // [2] career rival number (15 .. 1; 16 prologue, 0 unknown)
    float    pos[3];
    float    rot[4];        // orientation quaternion (x,y,z,w)
    float    linVel[3];
    float    angVel[3];
    float    speedMps;
    float    simTime;       // sender's game simulation clock (s) when this state was read
    // race progress of the sender's own racer (GRacerInfo), so standings rank them correctly
    uint8_t  inRace;
    uint8_t  finished;
    int16_t  laps;
    int16_t  checkpoints;
    int16_t  pursuitHeat;   // heat x10 of the sender's pursuit, 0 = not in a pursuit
    float    racePct;
    float    lapPct;
    uint32_t nisHash;       // cutscene the sender is in (scene name hash) or story movie it watches
                            // (bStringHash of the lower-case movie name, e.g. "blacklist_05"), 0 = none
    uint32_t nisVote;       // cutscene the sender wants skipped, 0 = no vote
    uint32_t eventHash;     // event the sender is in (race parameters set), 0 = free roam
    // what the sender's car is doing, so the other PC can show it (brake lights, front wheels, smoke,
    // nitrous): the car's IInput controls and its light bits (IVehicle+0x9C)
    float    steer;         // -1 (left) .. 1 (right)
    uint8_t  gas;           // 0..255
    uint8_t  brake;         // 0..255
    uint8_t  handbrake;     // 0..255
    uint8_t  nos;           // 1 = nitrous engaged (held and really burning)
    uint32_t glare;         // light bits: head / brake / reverse / signals
    uint32_t damageZones;   // body damage: 10 zones x 3 bits (IDamageable GetZoneDamage)
    uint32_t brokenLights;  // broken head / brake lights (IDamageableVehicle +0x5C bit mask)
    // the sender's own pursuit (each player has their own: it is only shown to the others)
    uint16_t unused116;     // (shared heat before COOP_VERSION 30) 0
    uint8_t  pursuitFlags;  // PURSUIT_* bits below
    uint8_t  skinSlots;     // the sender's car skin slots (16 raised, 12 the game's; 0 from older builds)
    uint16_t racerCars;     // the racer cars the sender's car-model pool holds (Opponents::RacerCarsFit); 0 from older builds
    uint16_t prologue;      // co-op in the prologue: Prologue::Encode (prologueutil.h); 0 from older builds
    // the sender's pursuit bar, drawn under ours (SharedPursuit::BarFromMeter): kind 0 none, 1 the chase bar
    // (value -100 busted .. 0 middle .. +100 evade), 2 the cooldown meter (value 0 .. 100 done)
    int8_t   pursuitBar;
    uint8_t  pursuitBarKind;
    uint8_t  unused2[2];    // (summed cop counts on the pursuit board before 30) 0
    uint8_t  feMode;        // the part of the game the sender is in: ModeUtil::Mode (modeutil.h), 0 = main menu / unknown
    uint8_t  pad2[3];       // [0] bit 0: on the Quick Race car screen (the car sent now is our pick, qrcarutil.h); bit 1: just reset, blinking
                            // [1] bit 0: the sender's horn sounds (hornutil.h); bit 1: a spike strip popped a tyre of theirs in the last
                            //     few seconds (noticeutil.h)
};
enum : uint8_t {
    PURSUIT_ACTIVE   = 1,   // in a pursuit that is still running (not busted / escaped)
    PURSUIT_SEEN     = 2,   // its own cops saw the sender in the last 7 s (local / vanilla)
    PURSUIT_COOLDOWN = 4,   // the cooldown runs
    PURSUIT_BUSTED   = 8,
    PURSUIT_ESCAPED  = 16,  // the pursuit just ended in an escape (held 4 s): the others show a notice
    PURSUIT_KNOWN_BITS = 0x1F,   // (32..128: the shared cooldown / escape / safehouse of builds before COOP_VERSION 30)
};

struct StatePacket {
    PacketHeader h;
    CarState s;
};

constexpr int CUSTOM_RECORD_SIZE = 0x198; // FECustomizationRecord (plain data: part indices, upgrades, tunings)

struct CarInfo {
    uint32_t carKey;      // vehicle model key (Attrib collection key), 0 = unknown
    uint8_t  hasCustom;
    uint8_t  pad[3];
    uint32_t customHash;  // FNV-1a of custom[], to detect changes cheaply
    uint8_t  custom[CUSTOM_RECORD_SIZE];
};

// host -> client, in a race: the race progress of the host's AI opponents (their racer slots), by
// TrafficEntry id. The client drives its own racers as copies of them with their AI off, so the game
// can't work their progress out itself (their distance to the next checkpoint comes from the AI).
struct RaceProgEntry {
    uint16_t id;          // TrafficEntry id of the opponent
    uint8_t  flags;       // bit0 = knocked out / out of the race, bit1 = finished
    uint8_t  pad;
    float    pct;         // race % (GRacerInfo +0x18)
    float    lapPct;      // lap % (+0x24)
    float    toNext;      // distance to the next checkpoint (+0xF8), m
    int16_t  laps, cps;   // laps done (+0x28), checkpoints this lap (+0x2C)
};
constexpr int MAX_RACEPROG = 16;
struct RaceProgPacket {
    PacketHeader h;
    uint8_t  count;
    uint8_t  pad[3];
    RaceProgEntry e[MAX_RACEPROG];
};
struct FollowPacket {
    PacketHeader h;
    uint32_t seq;
    float pos[3], fwd[3], right[3], quat[4];
};
// The grid slot the host's game gives the client at an event start: where its race built the client's
// racer (the replaced AI racer, the slot the intro shows them on), or - no racer for them there - a free
// slot of the host's grid. The client's AI racers follow the host's, so only the host's grid counts.
struct GridSlotPacket {
    PacketHeader h;
    uint32_t eventHash;
    float    pos[3];
    uint8_t  fromRacer;     // 1: the slot of the client's racer, 0: a free slot read from the host's grid
    uint8_t  pad[3];
};
// A police roadblock of the sender's pursuit (both directions). Repeated every second while it stands
// (alive 1), a few times when the game removed it (alive 0). Its cops come as the sender's cops in
// PKT_TRAFFIC (TrafficEntry flag TE_ROADBLOCK); the receiver builds the pieces itself (roadblock.inl).
struct RoadblockPacket {
    PacketHeader h;
    uint8_t  alive;       // Net::RoadblockMsg: 0 removed, 1 there, 2 "we drove through your roadblock d.id"
    uint8_t  ownerDodged; // with 1: the owner's own player has already driven through it (it counted it)
    uint8_t  pad[2];
    Roadblock::Desc d;
};
struct WeatherPacket {
    PacketHeader h;
    float rain, cloud;    // the host's rain model output (Rain::Update targets)
};
struct CarPartPacket {
    PacketHeader h;
    uint32_t id;          // carKey ^ customHash of the whole CarInfo
    uint8_t  index, count;
    uint16_t len;
    uint8_t  data[120];
};
struct CarPacket {
    PacketHeader h;
    CarInfo c;
};

struct TrafficEntry {
    uint16_t id;          // host-side id (stable while the car exists)
    uint16_t flags;       // bit0 = cop car, bit1 = race opponent, bit2 = cop in a pursuit (radar icon),
                          // bit3 = emulated physics on the owner (height from the road path: put the copy on the ground)
                          // bit4 = cop standing in a roadblock (TE_ROADBLOCK; sent first, shown even at the car limit)
                          // bit5 = wrecked (TE_WRECKED)
                          // bit6 = already rammed by a player (TE_RAMMED: counted once as a damaged cop, by either player)
    uint32_t model;       // model key (hash of the model name)
    uint32_t glare;       // light bits (IVehicle+0x9C): head/brake/reverse/signals/cop lights
    float    pos[3];
    float    rot[4];
    float    linVel[3];
    float    angVel[3];
};
constexpr int MAX_TRAFFIC_PER_PACKET = 20;
constexpr uint16_t TE_ROADBLOCK = 0x10;
constexpr uint16_t TE_RAMMED = 0x40;    // a cop the owner's game marks as damaged by the player (IPursuitAI DamagedByPerp)
constexpr uint16_t TE_WRECKED = 0x20;   // a cop car wrecked in the owner's game: not a cop on the other map / radar any more
struct EventPacket {
    PacketHeader h;
    uint32_t eventHash;   // Attrib::StringHash32 of the event ID
    char     eventId[40]; // e.g. "1.2.3"; [39] = 0x80 | race context (JoinUtil::ContextToWire), 0 from older builds;
                          // [38] = 0x80 | the other players its AI make room for (NetUtil::EventPlayersToWire), 0 = not sent;
                          // [37] = 0x80 | n: its races get more AI racers, up to n racer cars (Net::EventMoreAi;
                          //        0x80 = none), 0 = not sent
    uint8_t  quickRace[20];   // [0] = 1: [1..16] the quick race settings (quickraceutil.h), 0 = none; [17..19] spare
    uint32_t carKey, carHash; // PKT_EVENT: the sender's car (CarInfo carKey / customHash), sent just before; 0 = none
    uint32_t qrCarFor[MAX_PLAYERS];   // a quick race: the car (model key) the starter picked for each net slot, 0 = their own (qrcarutil.h)
};
struct RosterPacket {
    PacketHeader h;
    uint8_t  index, count;  // opponent index (construction order) / total AI opponents
    uint8_t  hasCustom;
    uint8_t  role;          // 0x80 | racer role (CoopRace::EncodeRosterRole); 0 from 1.7.9 and older (was padding)
    uint32_t carKey;        // model key the opponent was built with
    char     name[24];      // display name (may be empty)
    uint8_t  custom[CUSTOM_RECORD_SIZE];
};
struct RacerNamePacket {
    PacketHeader h;
    uint16_t id;           // TrafficEntry id of that racer
    char     name[30];
};
constexpr int FILE_CHUNK = 1024;
struct FileChunkPacket {
    PacketHeader h;
    uint32_t fileHash;     // FNV-1a of the whole file
    uint32_t size;         // whole file size
    uint64_t mtime;        // the owner's file time (FILETIME, UTC)
    uint16_t index, total; // chunk number / number of chunks
    char     owner[32];    // co-op player name the save belongs to
    char     profile[32];  // game profile (save) name
    uint8_t  data[FILE_CHUNK];
};
struct HitPacket {
    PacketHeader h;
    uint32_t hitSeq;       // the copies of one hit carry the same number
    float    dv[3];        // velocity the sender's car lost in the impact (m/s, world axes)
};
// Traffic bubbles (3+ players): the host decides whose traffic each client shows - its own (the host's,
// near it), another client's (the first player in that bubble), or its own game's (alone). Older builds
// ignore both packets; the host keeps the old rule (host traffic within 450 m) for a client that never
// said it does bubbles.
struct BubblePacket {
    PacketHeader h;
    uint8_t  source;       // host -> client: the slot whose traffic it shows (0 the host; its own slot: its own game's)
    uint8_t  pad;
    uint16_t members;      // host -> client: bit k = slot k shows the receiver's traffic (it sends its cars there)
};
struct FwdPacket {         // followed by a whole PKT_TRAFFIC / PKT_TRAILER / PKT_CARHIT / PKT_CARHOLD packet; the host sends that on with from = the sender
    PacketHeader h;
    uint8_t  to;           // the slot it is for
    uint8_t  pad[3];
};
struct XHitPacket {
    HitPacket hit;         // h.from: the player whose car hit
    uint8_t   to;          // the player whose car was hit (its Net slot)
    uint8_t   pad[3];
};
constexpr uint16_t CARHIT_WRECKED = 1;
struct CarHitPacket {
    PacketHeader h;
    uint32_t hitSeq;
    uint16_t id;           // TrafficEntry id of the car that was hit (owned by the receiver)
    uint16_t pad;          // bit0: CARHIT_WRECKED - "our hit wrecked your cop here": wreck it there too
    float    dv[3];
};
struct CarHoldPacket {
    PacketHeader h;
    uint16_t id;           // TrafficEntry id of the car (owned by the receiver)
    uint8_t  last;         // 1: the sender lets it go - the owner drives on from here
    uint8_t  pad;
    float    pos[3], rot[4], linVel[3], angVel[3];
};
struct RacerDropPacket {
    PacketHeader h;
    uint32_t eventHash;    // the race's event
    uint16_t slots;        // bit n: GRacerInfo slot n
    uint16_t spare;
};
struct TiresPacket {
    PacketHeader h;
    uint32_t stamp;        // the sender's tick count at this send
    uint8_t  state;        // tiresutil.h: two bits per tyre
    uint8_t  pad[3];
};
struct CribStatsPacket {
    PacketHeader h;
    int32_t  bounty, cash;
    uint8_t  pct;          // career completion 0..100
    uint8_t  pad[3];
};
struct BreakerPacket {
    PacketHeader h;
    float    pos[3];       // as the game hands it to GManager's icon-off call (0x5E4850)
    float    radius;
};
struct FileAckPacket {
    PacketHeader h;
    uint32_t fileHash;
};
struct FileReqPacket {     // (only received: see PKT_FILEREQ)
    PacketHeader h;
    char owner[32];
};
struct TrafficPacket {
    PacketHeader h;
    uint8_t  count;
    uint8_t  pad[3];
    float    simTime;     // host simulation clock (s) for all entries
    TrafficEntry e[MAX_TRAFFIC_PER_PACKET];
};
// The trailer of a semi truck in the owner's PKT_TRAFFIC (a trailer is its own car in the game, built
// and hitched by the truck itself, so it is never a traffic entry of its own). Same clock as the traffic
// packet; the receiver drives its own copy's trailer with it.
struct TrailerEntry {
    uint16_t id;          // TrafficEntry id of the truck pulling it
    uint8_t  flags;       // TRAILER_* bits below
    uint8_t  pad;
    uint32_t model;       // the trailer's model key (informational)
    float    pos[3];
    float    rot[4];
    float    linVel[3];
    float    angVel[3];
};
enum : uint8_t {
    TRAILER_HITCHED  = 1,   // hitched to its truck on the owner's PC
    TRAILER_EMULATED = 2,   // in the emulated physics mode there (height from the road path)
    TRAILER_KNOWN_BITS = 3,
};
constexpr int MAX_TRAILERS_PER_PACKET = 8;
struct TrailerPacket {
    PacketHeader h;
    uint8_t  count;
    uint8_t  pad[3];
    float    simTime;     // the same clock value as the traffic packet it belongs to
    TrailerEntry e[MAX_TRAILERS_PER_PACKET];
};
#pragma pack(pop)

constexpr uint32_t COOP_MAGIC   = 0x4F43574D; // "MWCO"
constexpr uint16_t COOP_VERSION = 36;   // 18: shared pursuits (CarState heat100 / pursuitFlags / bustSeq / coolLeft10)
                                        // 19: pursuit flags READY / EVADED / HIDING (an 18 build drops states carrying them)
                                        // 20: one cooldown for both, the other player's pursuit bar (CarState pursuitBar)
                                        // 21: a bust in a shared free-roam pursuit busts both; the bar is the game's meter value
                                        // 22: hits on the partner's cars (PKT_CARHOLD), a race loss is shared
                                        // 23: CarState copsNow / copsInvolved (summed cop counts on the pursuit board),
                                        //     TrafficEntry flag TE_WRECKED, PKT_BREAKER
                                        // 24: up to 8 players - PacketHeader.from, HelloPacket slot / maxPlayers
                                        // 25: players' racers after the AI ones, traffic bubbles, any player starts races
                                        // 26: HelloPacket modVersion; headers carry WIRE_VERSION
                                        // 27: pursuit flag SAFEHOUSE
                                        // 28: quick race settings with the event invitation (EventPacket quickRace)
                                        // 29: CarState 128 -> 132 bytes, EventPacket 80 -> 120 (the event's car / quick race cars)
                                        // 30: own pursuits - no shared heat / bust / cooldown / safehouse / credit (CarState
                                        //     fields unused, pursuit flags 16..128 gone, no PKT_PSTATS), no shared milestones
                                        //     (no PKT_MILESTONE), a race loss is no longer shared
                                        // 31: up to 16 racers - CarState racerCars / skinSlots, EventPacket more-AI count, PKT_RACERDROP
                                        // 32: CarState pad2[1] horn bit
                                        // 33: CarState pad2[1] spikes-hit bit, pursuitFlags escaped bit 16 (spiked / busted / escaped notices for the others)
                                        // 34: PKT_CRIBSTATS (career %, bounty, cash for the safehouse panel)
                                        // 35: PKT_TIRES (flat tyres)
                                        // 36: CarState pad2[0] reset-blink bit (no collisions with that player)

// The mod version (release builds stamp it: build.bat / tools\release.ps1)
#ifndef MWT_VERSION
#define MWT_VERSION "0.3.0-dev"
#endif
// What PacketHeader.version carries: the full mod version and the packet layout together, so games of
// different versions never talk (no mixed versions, no old protocols kept). The top bit keeps it apart
// from the plain layout numbers the builds before 1.10.3 sent.
constexpr uint16_t MakeWireVersion(const char* modVersion, uint16_t layout) {
    uint32_t h = 2166136261u;
    for (const char* p = modVersion; *p; ++p) h = (h ^ (uint8_t)*p) * 16777619u;
    h = (h ^ layout) * 16777619u;
    return (uint16_t)(0x8000u | ((h ^ (h >> 15)) & 0x7FFFu));
}
constexpr uint16_t WIRE_VERSION = MakeWireVersion(MWT_VERSION, COOP_VERSION);
static_assert(sizeof(MWT_VERSION) <= sizeof(HelloPacket::modVersion), "MWT_VERSION must fit the hello's modVersion (15 characters)");

struct NetStats {
    bool        connected = false;
    std::string peerName;
    uint32_t    peerColor = 0;          // ARGB the peer wants its blip shown in (0 = the game's colour)
    std::string peerAddr;
    int         pingMs = -1;
    uint32_t    lastRecvTick = 0;
    uint32_t    connectedTick = 0;      // when this connection began
    uint32_t    peerHearsUsTick = 0;    // last ping / pong from the peer: it only pings while it hears us
    uint32_t    packetsIn = 0, packetsOut = 0;
};

// Non-blocking UDP peer. All calls happen on the game thread (from the frame hook).
namespace Net {
    bool Init();        // binds socket according to g_cfg
    void SetDataDir(const char* dir); // where to keep the remembered peer car (scripts\)
    void Shutdown();
    void Stop();        // Shutdown + forget the connection and the other players (as if they all left)
    bool Restart();    // Shutdown + Init with the current g_cfg (settings changed in the game); a clean start of the connection
    void SendBye();     // tell the peer we're leaving (window closing); safe to call more than once
    void Poll();        // receive everything pending, handle hello/ping
    void SendState(const CarState& s);
    void SetLocalCar(const CarInfo& c);   // remembered and re-sent periodically / on change
    const CarInfo* PeerCar();              // nullptr until the peer told us its car (a quick race pick stands in, SetCarOverride)
    void SetOwnQrCars(uint32_t eventHash, const uint32_t* keys);   // our quick race: each slot's car, sent with the invitation
    uint32_t QrCarFor(uint32_t eventHash, int slot);                // the car the quick race's starter picked for that slot, 0 = none
    void SetCarOverride(int slot, uint32_t key);                    // this slot's car is `key` (stock) until they report it; 0 ends it
    void ClearCarOverrides();
    void Tick();        // periodic hello / ping / timeout handling

    // Latest snapshots from peer (newest first in [0]); valid == false if none
    struct Snapshot { bool valid = false; uint32_t recvTick = 0; uint32_t seq = 0; CarState s{}; };
    const Snapshot& Latest();
    const Snapshot& Previous();

    const NetStats& Stats();
    bool PeerSaidBye();   // the last disconnect was a clean bye (not a timeout)

    double NowMs();   // high-resolution clock (QueryPerformanceCounter), milliseconds
    double PeerClockOffsetMs();          // our clock minus the peer's (min one-way), from state packets
    void   SendTraffic(const TrafficEntry* e, int count, float simTime);
    // Local clock used to align remote motion with what this frame shows: the game's simulation
    // clock (set by the game layer); defaults to NowMs.
    extern double (*LocalClockMs)();
    // set by the game layer: called for every received traffic packet (sender time in ms)
    extern void (*OnTraffic)(const TrafficEntry* e, int count, double sendMs);
    void   SendTrailers(const TrailerEntry* e, int count, float simTime);
    extern void (*OnTrailers)(const TrailerEntry* e, int count, double sendMs);
    void SendEvent(uint32_t eventHash, const char* eventId, int context = -1);   // context: GRaceStatus race context (-1 = not sent)
    void SetOwnQuickRace(uint32_t eventHash, const uint8_t* settings);   // our quick race's settings (16 bytes), sent with its invitation; nullptr clears
    bool ReceivedQuickRace(uint32_t eventHash, uint8_t* out);           // the settings that came with that event's invitation
    int  LastEventFrom();      // the Net slot of the player who sent the last event
    bool EventCarArrived(uint32_t eventHash);   // the car that event's invitation named is the one we have for its sender (or none named)
    int  LastRosterFrom();     // ... and the last roster packet
    int  LastEventContext();   // race context of the last event invitation received (-1 = an older build)
    int  EventPlayers(uint32_t eventHash);              // the other players that event's AI make room for (-1 = not decided)
    int  EventMoreAi(uint32_t eventHash);               // n > 0: more AI racers, up to n racer cars (16 skin slots everywhere, the smallest car pool's count), 0 no, -1 not decided
    void SetEventMoreAi(uint32_t eventHash, int on);    // (the game that starts it decides; it comes with the event)
    void SetEventPlayers(uint32_t eventHash, int n);    // (the game that starts it decides; the host passes it on)
    extern void (*OnEvent)(uint32_t eventHash, const char* eventId);
    void SendRoster(const RosterPacket& p);                 // header is filled in here; sent 3x
    extern void (*OnRoster)(const RosterPacket& p);
    void SendRacerName(uint16_t id, const char* name);
    void SendRestart(uint32_t eventHash, uint32_t seq);
    void SendWeather(float rain, float cloud);
    void SendGridSlot(uint32_t eventHash, const float* pos, bool fromRacer);   // host
    void SendGridSlotTo(int slot, uint32_t eventHash, const float* pos);       // host: to one extra client (slot 2+)
    bool PeerGridSlot(uint32_t eventHash, float* pos, bool* fromRacer = nullptr);   // client: the host's slot for us in this event
    // alive: still there (ownerDodged: the owner's player has driven through it), or removed
    void SendRoadblock(const Roadblock::Desc& d, bool alive, bool ownerDodged = false);
    // to the owner: our player drove through its roadblock d.id (counted here; its game must not count it again)
    void SendRoadblockDodged(const Roadblock::Desc& d);
    enum RoadblockMsg { RB_MSG_REMOVED = 0, RB_MSG_ALIVE = 1, RB_MSG_DODGED = 2 };
    extern void (*OnRoadblock)(const Roadblock::Desc& d, int msg, bool ownerDodged);
    bool PeerWeather(float& rain, float& cloud);              // the host's, if one came in the last 3 s      // a repeat carries the same seq
    void SendNisSkip(uint32_t sceneHash);
    // owner: the slot whose car it is (a client: its bubble owner's cars go to that player through the host)
    void SendCarHit(uint16_t id, const float* dv, int owner = 0);
    extern void (*OnCarHit)(uint16_t id, const float* dv);
    void SendCarWreck(uint16_t id, int owner = 0);
    extern void (*OnCarWreck)(uint16_t id);
    void SendCarHold(uint16_t id, bool last, const float* pos, const float* rot, const float* vel, const float* av, int owner = 0);
    extern void (*OnCarHold)(const CarHoldPacket& p);
    void SendBreaker(const float* pos, float radius);          // sent 3 times (hiding an icon twice is harmless)
    extern void (*OnBreaker)(const float* pos, float radius);
    void SendRacerDrop(uint32_t eventHash, uint16_t slots);    // sent 3 times (knocking out twice is harmless)
    extern void (*OnRacerDrop)(uint32_t eventHash, uint16_t slots);
    void SendTires(uint8_t state, uint32_t stamp);              // our flat tyres (grouped, relayed by the host)
    extern void (*OnTires)(int slot, uint8_t state, uint32_t stamp);
    void SendCribStats(int pct, int bounty, int cash);           // the group's safehouse panels (grouped, relayed by the host)
    extern void (*OnCribStats)(int slot, int pct, int bounty, int cash);
    extern void (*OnFollow)(const float* pos, const float* fwd, const float* right, const float* quat);
    extern void (*OnRaceProg)(const RaceProgEntry* e, int count);
    void SendRaceProg(const RaceProgEntry* e, int count);
    void SendFollow(const float* pos, const float* fwd, const float* right, const float* quat);
    void SendHit(const float* dv);
    extern void (*OnHit)(const float* dv);
    // 3+ players: our car hit player `slot`'s car (not the partner's); OnHitFrom: player `slot` hit ours
    void SendHitTo(int slot, const float* dv);
    extern void (*OnHitFrom)(int slot, const float* dv);
    extern void (*OnNisSkip)(uint32_t sceneHash);
    extern void (*OnRestart)(uint32_t eventHash, uint32_t seq);
    extern void (*OnRacerName)(uint16_t id, const char* name);

    // Snapshot interpolation: state of the remote car as it was `delayMs` ago (in sender time),
    // blended between the two surrounding packets (Hermite on position using velocities,
    // normalized-lerp on rotation). Extrapolates up to 250 ms when packets are late.
    // Returns false if there is no data. *extrapolatedMs = how far past the newest packet we are.
    bool SampleRemote(double delayMs, CarState& out, double* extrapolatedMs = nullptr);

    // ---- more than two players ----
    // The partner above (Latest / PeerCar / Stats / SampleRemote ...) is the "primary" one: on a client the
    // host (slot 0), on the host its first client (slot 1). Every other player is an "extra" one, by slot
    // (1..7; never our own slot nor the primary's). On a client they come relayed by the host.
    int  SelfSlot();              // host 0; client: the slot the host gave us (0 until it told us)
    int  PrimarySlot();           // host 1, client 0
    int  MaxPlayers();            // host: its MaxPlayers; client: what the host told us (8 before that)
    int  PlayerCount();           // connected players counting us
    bool ExtraConnected(int slot);
    uint32_t SlotSince(int slot);   // tick the slot's current player connected; 0: nobody there
    bool ExtraBecamePrimary(int slot);                // host: that player just took the primary's place (2 s)
    const char* ExtraName(int slot);                  // "" if none
    int ExtraPingMs(int slot);                        // host: round trip to that player (-1 unknown)
    const CarInfo* ExtraCar(int slot);                // nullptr until it told us its car
    const Snapshot& ExtraLatest(int slot);
    bool SampleExtra(int slot, double delayMs, CarState& out, double* extrapolatedMs = nullptr);
    // host: its traffic / trailers for one extra client (around that player; SendTraffic goes to the primary)
    void SendTrafficTo(int slot, const TrafficEntry* e, int count, float simTime);
    void SendTrailersTo(int slot, const TrailerEntry* e, int count, float simTime);
    // traffic bubbles (see BubblePacket)
    void SendBubble(int slot, int source, uint16_t members);     // host: to that client; client: "I do bubbles" (to the host)
    bool BubbleCapable(int slot);                                 // host: that client does bubbles (said so lately)
    int  BubbleSource();                                          // client: whose traffic we show (-1: no word lately - the old rule)
    uint16_t BubbleMembers();                                     // client: the slots that show our traffic
    int  TrafficFrom();                                           // the slot the traffic / trailer packet being handled comes from
    // in a callback: the slot of the player whose packet it is (pursuit stats, milestones, follows,
    // roadblocks, breakers, restarts, intro skips come from every player, relayed by the host)
    int  PacketFrom();
    const char* SlotName(int slot);                               // the partner's or an extra player's name ("" if none)
    bool ExtraClockOffsetMs(int k, double& out);                  // our clock minus player k's (from its relayed states)
    // client: our traffic / trailers for another client of our bubble (through the host)
    void SendTrafficVia(int slot, const TrafficEntry* e, int count, float simTime);
    void SendTrailersVia(int slot, const TrailerEntry* e, int count, float simTime);
    // The other player's race % now (their newest one moved on by their recent rate, see
    // NetUtil::RacePctAt; `aheadMs` = how far past our clock mapping to look, e.g. half the ping).
    // False if there is no data.
    bool RemoteRacePctNow(double aheadMs, float& pct);
    const char* LastError();
    const char* VersionMismatch();   // "" or the warning to keep on screen: another version tried to connect

#ifdef MWT_TESTS
    // Test hooks (tests\, built with /DMWT_TESTS; not part of the plugin).
    void Test_Reset();                      // every global back to its start-up value, socket closed
    void Test_HandlePacket(const void* buf, int len, uint32_t fromIp, uint16_t fromPort); // as if received (host byte order)
    void Test_SetTick(bool on, uint32_t ms = 0);          // replace GetTickCount() inside net.cpp
    void Test_SetCapture(void (*fn)(const void* data, int len)); // receive what would be sent (no socket needed)
    void Test_SetCaptureTo(void (*fn)(uint32_t ip, uint16_t port, const void* data, int len)); // the same with the address
    void Test_SetPeer(uint32_t ip, uint16_t port);        // what Init does for a client (host byte order)
    struct TestState { bool havePeer; uint32_t peerIp; uint16_t peerPort; uint32_t lastStateSeq; int ringCount; bool leaving; bool socketOpen; };
    TestState Test_GetState();
#endif
}
