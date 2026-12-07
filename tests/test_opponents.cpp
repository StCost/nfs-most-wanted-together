// Fixed AI opponents: name seeds and the opponents book (src/opponentsutil.h).
#include "mwt_test.h"
#include "../src/opponentsutil.h"

using namespace Opponents;

TEST(opponents_name_seed_is_fixed_per_event_and_slot) {
    CHECK(NameSeed(0x8B0E928A, 1) == NameSeed(0x8B0E928A, 1));     // every restart, both games
    CHECK(NameSeed(0x8B0E928A, 1) != NameSeed(0x8B0E928A, 2));     // another racer
    CHECK(NameSeed(0x8B0E928A, 1) != NameSeed(0x1234, 1));         // another event
    for (int s = 0; s < 16; ++s) CHECK(NameSeed(0, s) != 0);       // never the generator's dead seed
}

TEST(opponents_book_replays_the_first_build) {
    Book b;
    uint8_t rec[kRecordBytes]; for (int i = 0; i < kRecordBytes; ++i) rec[i] = (uint8_t)i;
    CHECK(b.Get(7, 0) == nullptr);
    CHECK(b.Put(7, 0, 0xAAAA, rec));
    CHECK(b.Put(7, 1, 0xBBBB, nullptr));
    CHECK(!b.Put(7, 0, 0xCCCC, rec));            // already there: the first build stays
    CHECK(!b.Put(7, 3, 0xDDDD, rec));            // a gap: not in order
    CHECK(!b.Put(8, 1, 0xDDDD, rec));            // a new event starts at its first racer
    CHECK(!b.Put(0, 0, 0xDDDD, rec));
    CHECK(!b.Put(7, kMaxPerEvent, 1, rec));
    CHECK(b.Count(7) == 2);
    const Entry* e = b.Get(7, 0);
    CHECK(e && e->key == 0xAAAA && e->hasCustom && e->custom[100] == 100);
    e = b.Get(7, 1);
    CHECK(e && e->key == 0xBBBB && !e->hasCustom);
    CHECK(b.Get(7, 2) == nullptr);
}

TEST(opponents_book_save_and_load) {
    Book b;
    uint8_t rec[kRecordBytes] = {}; rec[5] = 42;
    b.Put(1, 0, 11, rec); b.Put(1, 1, 12, rec); b.Put(2, 0, 21, nullptr);
    std::vector<uint8_t> f = b.Save();
    Book c;
    CHECK(c.Load(f.data(), f.size()));
    CHECK(c.Events() == 2 && c.Count(1) == 2 && c.Count(2) == 1);
    CHECK(c.Get(1, 1)->key == 12 && c.Get(1, 1)->custom[5] == 42);
    CHECK(!c.Get(2, 0)->hasCustom);
    // damaged files: refused, nothing half loaded
    for (size_t cut = 0; cut + 1 < f.size(); cut += 97) CHECK(!c.Load(f.data(), cut) && c.Events() == 0);
    std::vector<uint8_t> bad = f; bad[0] ^= 1;
    CHECK(!c.Load(bad.data(), bad.size()));
    CHECK(!c.Load(nullptr, 0));
}

TEST(opponents_book_keeps_the_newest_events) {
    Book b;
    for (uint32_t h = 1; h <= (uint32_t)kMaxEvents + 5; ++h) b.Put(h, 0, h, nullptr);
    CHECK((int)b.Events() == kMaxEvents);
    CHECK(b.Count(1) == 0 && b.Count(kMaxEvents + 5) == 1);
    b.Forget(kMaxEvents + 5);
    CHECK(b.Count(kMaxEvents + 5) == 0);
}

TEST(opponents_new_build) {
    CHECK(NewBuild(0, 5, 0));                    // another event
    CHECK(!NewBuild(5, 5, 200));                 // the same build (racers come one after another)
    CHECK(NewBuild(5, 5, kNewBuildGapMs));       // a restart of the same event
}

TEST(opponents_ai_dropped_for_players_that_dont_fit) {
    CHECK_EQ(kSkinSlots, 16);
    CHECK_EQ(AiOpponentsToDrop(1, 3, 7), 0);        // 3 AI + 8 players: 11 skins, fits
    CHECK_EQ(AiOpponentsToDrop(1, 7, 7), 0);        // 7 AI + 8 players: 15, fits
    CHECK_EQ(AiOpponentsToDrop(1, 8, 7), 0);        // 8 AI + 8 players: 16 skins, fits (no AI dropped any more)
    CHECK_EQ(AiOpponentsToDrop(1, 9, 7), 1);        // 9 AI: one makes room
    CHECK_EQ(AiOpponentsToDrop(1, 12, 7), 4);
    CHECK_EQ(AiOpponentsToDrop(10, 6, 7), 5);       // one AI always stays
    CHECK_EQ(AiOpponentsToDrop(1, 1, 7), 0);
    CHECK_EQ(AiOpponentsToDrop(1, 0, 7), 0);
    CHECK_EQ(AiOpponentsToDrop(1, 6, 0), 0);
    CHECK_EQ(AiOpponentsToDrop(10, 5, 3), 2);       // racer room (16) is the limit here
    // the game's 12 slots (not raised): as before
    CHECK_EQ(AiOpponentsToDrop(1, 3, 7, kGameSkinSlots), 0);
    CHECK_EQ(AiOpponentsToDrop(1, 5, 7, kGameSkinSlots), 1);
    CHECK_EQ(AiOpponentsToDrop(1, 10, 7, kGameSkinSlots), 6);
}

TEST(opponents_pool_caps_more_ai) {
    // the car model pool: 115536 KB (MWT's +64 MB) holds all 16 racer cars, 82768 KB (+32 MB) 12, the game's 50000 KB 7
    CHECK_EQ(RacerCarsFit(115536u * 1024), 16);
    CHECK_EQ(RacerCarsFit(82768u * 1024), 12);
    CHECK_EQ(RacerCarsFit(50000u * 1024), 7);
    CHECK_EQ(RacerCarsFit(0), 1);
    CHECK_EQ(RacerCarsFit(0xFFFFFFFFu), kMaxRacers);
    CHECK_EQ(ExtraAiOpponents(1, 3, 7, 0, kSkinSlots, 12), 1);    // 8 players + 3 AI = 11: 1 more -> 12 cars
    CHECK_EQ(ExtraAiOpponents(1, 3, 1, 14, kSkinSlots, 12), 7);   // a test's 14 AI, 2 players: 12 cars
    CHECK_EQ(ExtraAiOpponents(1, 3, 8, 0, kSkinSlots, 12), 0);    // the players fill it: none
    CHECK_EQ(ExtraAiOpponents(1, 3, 7, 0, kSkinSlots, 20), 5);    // past 16: 16 still the limit
    for (int cars = 1; cars <= 16; ++cars)
        for (int others = 0; others < 8; ++others)
            for (int ai = 1; ai <= 8; ++ai) {
                int x = ExtraAiOpponents(1, ai, others, 14, kSkinSlots, cars);
                CHECK(x == 0 || 1 + ai + others + x <= cars);
            }
}

TEST(opponents_as_many_ai_as_players) {
    // (have = 1: us; others = the other players)
    CHECK_EQ(ExtraAiOpponents(1, 3, 7), 5);         // 8 players, 3 AI: 5 more -> 8 AI, 16 racers
    CHECK_EQ(ExtraAiOpponents(1, 1, 7), 7);         // a 1-opponent event too
    CHECK_EQ(ExtraAiOpponents(1, 8, 7), 0);         // the event has 8 already
    CHECK_EQ(ExtraAiOpponents(1, 9, 7), 0);         // more AI than players: none added
    CHECK_EQ(ExtraAiOpponents(1, 3, 1), 0);         // 2 players, 3 AI
    CHECK_EQ(ExtraAiOpponents(1, 1, 1), 1);         // 2 players, 1 AI: 2 AI
    CHECK_EQ(ExtraAiOpponents(1, 3, 4), 2);         // 5 players: 5 AI
    CHECK_EQ(ExtraAiOpponents(1, 3, 0), 0);         // alone
    CHECK_EQ(ExtraAiOpponents(1, 0, 7), 0);         // an event without AI racers stays without
    for (int others = 0; others < 8; ++others)      // never past 16 racers
        for (int ai = 1; ai <= 8; ++ai)
            CHECK(1 + ai + ExtraAiOpponents(1, ai, others) + others <= kMaxRacers);
    CHECK_EQ(ExtraAiOpponents(5, 3, 7), 1);         // racer room is the limit
    CHECK_EQ(ExtraAiOpponents(1, 3, 1, 14), 11);    // a test's minimum: 2 players + 14 AI = 16
    CHECK_EQ(ExtraAiOpponents(1, 3, 1, 20), 11);    // ... never past 16
    CHECK_EQ(ExtraAiOpponents(1, 3, 7, 2), 5);      // the players' count wins over a smaller minimum
    CHECK_EQ(ExtraAiOpponents(1, 3, -1), 0);
    CHECK_EQ(ExtraAiOpponents(1, 3, 7, 0, kGameSkinSlots), 0);   // skin slots not raised: no more AI
    CHECK_EQ(ExtraAiOpponents(1, 1, 1, 14, kGameSkinSlots), 0);
}
