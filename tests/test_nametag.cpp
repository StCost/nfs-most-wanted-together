// Player name tags (src/nametag.h): 3 letters, upper case, no two alike.
#include "mwt_test.h"
#include "../src/nametag.h"

using namespace NameTag;

TEST(nametag_base_first_three_upper) {
    CHECK_STR(Base("StCost", 1).s, "STC");
    CHECK_STR(Base("a-b c_d", 1).s, "ABC");
    CHECK_STR(Base("Jo", 2).s, "JO");
    CHECK_STR(Base("x9z9", 0).s, "X9Z");
}

TEST(nametag_base_no_letters) {
    CHECK_STR(Base("", 3).s, "P4");
    CHECK_STR(Base(nullptr, 0).s, "P1");
    CHECK_STR(Base("\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD", 5).s, "P6");   // Cyrillic only
    CHECK_STR(Base("\xD0\x98van", 5).s, "VAN");
}

TEST(nametag_all_unique) {
    const char* names[8] = { "MWT", "MWT", "MWT", "Jo", "Jo", "", "P2", "Bob" };
    bool present[8] = { true, true, true, true, true, true, true, false };
    Tag t[8];
    All(names, present, 8, t);
    CHECK_STR(t[0].s, "MWT");
    CHECK_STR(t[1].s, "MW2");
    CHECK_STR(t[2].s, "MW3");
    CHECK_STR(t[3].s, "JO");
    CHECK_STR(t[4].s, "JO5");
    CHECK_STR(t[5].s, "P6");
    CHECK_STR(t[6].s, "P2");     // its own name, not taken
    CHECK_STR(t[7].s, "");       // not here
    for (int a = 0; a < 7; ++a) for (int b = a + 1; b < 7; ++b) CHECK(!Same(t[a], t[b]));
}

TEST(nametag_absent_slots_free_their_tag) {
    const char* names[3] = { "Ann", "Ann", "Ann" };
    bool present[3] = { false, true, true };
    Tag t[3];
    All(names, present, 3, t);
    CHECK_STR(t[1].s, "ANN");
    CHECK_STR(t[2].s, "AN3");
}
