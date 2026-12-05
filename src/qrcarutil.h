// Quick race cars together. Each game builds the other players' racers from the cars they last told it about,
// and in a quick race those were their free-roam cars: their racers came out as the wrong cars and the games
// let go of them (the leftover AI racer then carried the player's name and marker). Now the game that starts
// a quick race decides every player's car before its race is built: a player on their own Quick Race car
// screen keeps the car they have there (it is sent while they look), anyone else gets a random stock car of
// the starter's. The picks go out with the invitation; each joining game sets its own car to its pick.
// Pure logic, tested in test_util.
#pragma once
#include <cstdint>
#include <cstring>

namespace QrCars {
    constexpr int kSlots = 8;          // MAX_PLAYERS

    // the starter's pick for another player: 0 = their own (they are on their car screen), else a random car
    // from the pool (the starter's unlocked stock cars)
    inline uint32_t PickFor(bool onTheirCarScreen, const uint32_t* pool, int n, uint32_t rnd) {
        if (onTheirCarScreen || !pool || n <= 0) return 0;
        return pool[rnd % (uint32_t)n];
    }

    // the picks per event: our own (we started it) and the ones invitations brought (joined, or passed on)
    struct Store {
        struct Entry { uint32_t hash = 0; uint32_t key[kSlots] = {}; };
        Entry own, recv[4];
        int next = 0;
        static bool Any(const uint32_t* k) { for (int i = 0; i < kSlots; ++i) if (k[i]) return true; return false; }
        void SetOwn(uint32_t hash, const uint32_t* keys) { own.hash = hash; memcpy(own.key, keys, sizeof(own.key)); }
        // an invitation's picks (all zero: everyone keeps their own - an older entry for that event goes)
        void Received(uint32_t hash, const uint32_t* keys) {
            if (!hash || !keys) return;
            for (Entry& e : recv) if (e.hash == hash) { memcpy(e.key, keys, sizeof(e.key)); return; }
            if (!Any(keys)) return;
            Entry& e = recv[next]; next = (next + 1) % 4;
            e.hash = hash; memcpy(e.key, keys, sizeof(e.key));
        }
        const Entry* Find(uint32_t hash) const {
            if (!hash) return nullptr;
            if (own.hash == hash) return &own;
            for (const Entry& e : recv) if (e.hash == hash) return &e;
            return nullptr;
        }
        bool ForSend(uint32_t hash, uint32_t* out) const {
            const Entry* e = Find(hash);
            if (!e) return false;
            memcpy(out, e->key, sizeof(e->key));
            return true;
        }
        // what a joining game takes: only picks an invitation brought (never our own older start of that event)
        uint32_t ForJoin(uint32_t hash, int slot) const {
            if (!hash || slot < 0 || slot >= kSlots) return 0;
            for (const Entry& e : recv) if (e.hash == hash) return e.key[slot];
            return 0;
        }
    };

    // a stand-in for a player's car until they drive the picked one: it ends when they tell us that car
    // (their own report then carries its parts) or when the event is over. Their game may not have the
    // picked car (an added car of the starter's): it then builds its own pick - the stand-in also ends on
    // any other car they report after the pick (keyAtPick: what they reported before it), and on any car
    // they report while they drive in the race (that is the car they race in).
    inline bool OverrideEnds(uint32_t overrideKey, uint32_t reportedKey, uint32_t keyAtPick = 0, bool reportedInRace = false) {
        if (!overrideKey || !reportedKey) return false;
        return reportedKey == overrideKey || reportedKey != keyAtPick || reportedInRace;
    }
}
