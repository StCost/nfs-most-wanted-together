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

namespace {
    const uint32_t kPal[8] = { 0xFFFFD040, 0xFF40C8FF, 0xFFFF8C30, 0xFF70F060, 0xFFFF60D0, 0xFFFFF060, 0xFFB090FF, 0xFF20D0A0 };
    const uint32_t kSpare[1] = { 0xFFF0F0F0 };
    uint32_t Col(int k, int primary, uint32_t peer) { return Paint::SlotColor(kPal, 8, kSpare, 1, k, primary, peer); }
    // every colour on one screen: the partner's paint (if known) and slots 1..7 except the partner
    void CheckScreen(int primary, uint32_t peer) {
        uint32_t shown[9]; int n = 0;
        if (peer) shown[n++] = peer;
        for (int k = 1; k < 8; ++k) if (k != primary) shown[n++] = Col(k, primary, peer);
        for (int a = 0; a < n; ++a) for (int b = a + 1; b < n; ++b) CHECK(!Paint::LooksAlike(shown[a], shown[b]));
    }
}

TEST(paint_slot_palette_unlike) {
    for (int a = 1; a < 8; ++a) for (int b = a + 1; b < 8; ++b) CHECK(!Paint::LooksAlike(kPal[a], kPal[b]));
    for (int a = 1; a < 8; ++a) CHECK(!Paint::LooksAlike(kPal[a], kSpare[0]));
}

TEST(paint_slot_color_no_paint) {
    // no partner paint yet: every slot keeps its own entry, host (primary 1) and client (primary 0) alike
    for (int k = 0; k < 8; ++k) { CHECK_EQ(Col(k, 1, 0), kPal[k]); CHECK_EQ(Col(k, 0, 0), kPal[k]); }
    CheckScreen(1, 0); CheckScreen(0, 0);
}

TEST(paint_slot_color_moves_off_partner_paint) {
    // partner's car orange (D65100): only slot 2 (orange) moves, to a free colour; the others stay put
    for (int primary = 0; primary <= 1; ++primary) {
        uint32_t p2 = Col(2, primary, 0xFFD65100);
        CHECK(p2 != kPal[2]);
        for (int k = 3; k < 8; ++k) CHECK_EQ(Col(k, primary, 0xFFD65100), kPal[k]);
        CheckScreen(primary, 0xFFD65100);
    }
    // the host's view (primary 1) and a client's (primary 0) agree on slots 2-7 for the same paint
    for (int k = 2; k < 8; ++k) CHECK_EQ(Col(k, 1, 0xFFD65100), Col(k, 0, 0xFFD65100));
}

TEST(paint_slot_color_many_paints) {
    // any paint: no two colours on a screen look alike, both roles
    const uint32_t paints[] = { 0xFFD65100, 0xFF40C8FF, 0xFFFFE070, 0xFF20D0A0, 0xFFF0F0F0, 0xFFFF60D0, 0xFF101010, 0xFFB090FF, 0xFF70F060 };
    for (uint32_t p : paints) { CheckScreen(1, p); CheckScreen(0, p); }
    CHECK_EQ(Paint::SlotColor(nullptr, 8, kSpare, 1, 2, 1, 0), 0u);
    CHECK_EQ(Col(99, 1, 0), kPal[0]);
    CHECK_EQ(Col(1, 1, 0xFF40C8FF), kPal[1]);   // the partner's own slot entry is never used for drawing
}
