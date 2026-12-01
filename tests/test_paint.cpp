#include "mwt_test.h"
#include "../src/paintutil.h"
#include <cstring>

TEST(paint_base_index_slot_76) {
    uint8_t rec[0x198]{};
    CHECK_EQ(Paint::BasePaintIndex(rec, sizeof(rec)), 0);
    int16_t idx = 1234;
    memcpy(rec + 76 * 2, &idx, 2);
    CHECK_EQ(Paint::BasePaintIndex(rec, sizeof(rec)), 1234);
    idx = -1;
    memcpy(rec + 76 * 2, &idx, 2);
    CHECK_EQ(Paint::BasePaintIndex(rec, sizeof(rec)), -1);
    CHECK_EQ(Paint::BasePaintIndex(rec, 10), -1);
    CHECK_EQ(Paint::BasePaintIndex(nullptr, 0x198), -1);
    uint8_t out[0x198]{};
    Paint::SetBasePaintIndex(out, sizeof(out), 77);
    CHECK_EQ(Paint::BasePaintIndex(out, sizeof(out)), 77);
}

TEST(paint_pack_argb) {
    CHECK_EQ(Paint::PackArgb(0xE2, 0x6C, 0x12), 0xFFE26C12u);
    CHECK_EQ(Paint::PackArgb(0x90, 0x20, 0xC0), 0xFF9020C0u);
    CHECK_EQ(Paint::PackArgb(-4, 300, 7), 0xFF00FF07u);
}

TEST(paint_purple_score) {
    CHECK(Paint::PurpleScore(0x90, 0x20, 0xC0) > 0);
    CHECK_EQ(Paint::PurpleScore(0xE2, 0x6C, 0x12), -1);
    CHECK(Paint::PurpleScore(0x90, 0x20, 0xC0) > Paint::PurpleScore(0x60, 0x20, 0x80));
}

TEST(paint_slot_color_distinct) {
    const uint32_t c[8] = { 0xFFFFD040, 0xFF40C8FF, 0xFFFF8C30, 0xFF70F060, 0xFFFF60D0, 0xFFFFF060, 0xFFB090FF, 0xFFFF5050 };
    // no partner paint: every slot keeps its own entry
    CHECK_EQ(Paint::SlotColor(c, 8, 2, 1, 0), 0xFFFF8C30u);
    CHECK_EQ(Paint::SlotColor(c, 8, 3, 1, 0), 0xFF70F060u);
    // the partner's car is orange (D65100): player 3 (slot 2, orange) moves to the next free colour
    uint32_t p3 = Paint::SlotColor(c, 8, 2, 1, 0xFFD65100);
    CHECK(!Paint::LooksAlike(p3, 0xFFD65100));
    CHECK_EQ(p3, 0xFF70F060u);
    // and player 4 then doesn't take the same one
    uint32_t p4 = Paint::SlotColor(c, 8, 3, 1, 0xFFD65100);
    CHECK(p4 != p3 && !Paint::LooksAlike(p4, p3) && !Paint::LooksAlike(p4, 0xFFD65100));
    // all 6 extra slots differ from the partner and from each other where the palette allows
    uint32_t got[8] = {};
    for (int k = 2; k < 8; ++k) got[k] = Paint::SlotColor(c, 8, k, 1, 0xFF40C8FF);   // partner blue
    for (int k = 2; k < 8; ++k) CHECK(!Paint::LooksAlike(got[k], 0xFF40C8FF));
    for (int a = 2; a < 8; ++a) for (int b = a + 1; b < 8; ++b) CHECK(got[a] != got[b]);
    CHECK_EQ(Paint::SlotColor(nullptr, 8, 2, 1, 0), 0u);
    CHECK_EQ(Paint::SlotColor(c, 8, 99, 1, 0), 0xFFFFD040u);
}
