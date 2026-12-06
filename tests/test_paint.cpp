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
    const uint32_t kSpare[4] = { 0xFFC000FF, 0xFFA0FF00, 0xFF3050FF, 0xFFFF2060 };
    const uint32_t kPaints[] = { 0xFFD65100, 0xFF40C8FF, 0xFFFFE070, 0xFF20D0A0, 0xFFF0F0F0, 0xFFFF60D0, 0xFF101010, 0xFFB090FF,
                                 0xFF70F060, 0xFFFF8C30, 0xFFFFD040, 0xFFC000FF, 0xFFFF2060, 0xFF3050FF };
    uint32_t Col(int k, uint32_t peer) { return Paint::SlotColor(kPal, 8, kSpare, 4, k, peer); }
    // every colour on one screen: the partner's paint (if known) and slots 1..7 except the partner
    void CheckScreen(int primary, uint32_t peer) {
        uint32_t shown[9]; int n = 0;
        if (peer) shown[n++] = peer;
        for (int k = 1; k < 8; ++k) if (k != primary) shown[n++] = Col(k, peer);
        for (int a = 0; a < n; ++a) for (int b = a + 1; b < n; ++b) CHECK(!Paint::LooksAlike(shown[a], shown[b]));
    }
}

TEST(paint_slot_palette_unlike) {
    // slots 1..7 and the spares: no two look alike, and no spare is near white / grey (HUD text)
    uint32_t all[11]; int n = 0;
    for (int a = 1; a < 8; ++a) all[n++] = kPal[a];
    for (uint32_t s : kSpare) all[n++] = s;
    for (int a = 0; a < n; ++a) for (int b = a + 1; b < n; ++b) CHECK(!Paint::LooksAlike(all[a], all[b]));
    for (uint32_t s : kSpare) { CHECK(!Paint::LooksAlike(s, 0xFFF0F0F0)); CHECK(!Paint::LooksAlike(s, 0xFF808080)); }
}

TEST(paint_slot_color_no_paint) {
    // no partner paint yet: every slot keeps its own entry
    for (int k = 0; k < 8; ++k) CHECK_EQ(Col(k, 0), kPal[k]);
    CheckScreen(1, 0); CheckScreen(0, 0);
}

TEST(paint_slot_color_moves_off_partner_paint) {
    // partner's car orange (D65100): only slot 2 (orange) moves, to a free colour; the others stay put
    uint32_t p2 = Col(2, 0xFFD65100);
    CHECK(p2 != kPal[2] && !Paint::LooksAlike(p2, 0xFFD65100));
    for (int k = 1; k < 8; ++k) if (k != 2) CHECK_EQ(Col(k, 0xFFD65100), kPal[k]);
    // partner teal (slot 7's entry): slot 7 moves to a spare, not near white
    uint32_t p7 = Col(7, 0xFF20D0A0);
    CHECK(!Paint::LooksAlike(p7, 0xFF20D0A0) && !Paint::LooksAlike(p7, 0xFFF0F0F0));
}

TEST(paint_slot_color_many_paints) {
    // any paint: no two colours on the host's screen (partner = slot 1) or a client's (partner = slot 0)
    // look alike; the colour doesn't depend on which slot is the partner, so both give each player the same
    for (uint32_t p : kPaints) { CheckScreen(1, p); CheckScreen(0, p); }
    CHECK_EQ(Paint::SlotColor(nullptr, 8, kSpare, 4, 2, 0), 0u);
    CHECK_EQ(Col(99, 0), kPal[0]);
}

TEST(paint_slot_color_fallback_farthest) {
    // no spare and every palette entry taken: the moved slot gets the candidate farthest from the taken ones
    const uint32_t pal[3] = { 0xFF000000, 0xFFFF0000, 0xFFFF2000 };   // slots 1 and 2 alike
    uint32_t got = Paint::SlotColor(pal, 3, nullptr, 0, 2, 0xFFFF1000);
    // candidates pal[1] and pal[2] both clash with the paint; the farther one from {paint, ...} wins, deterministic
    CHECK_EQ(got, pal[2]);   // slot 1 moved first and took pal[1] (tie, lowest index); pal[2] is farther from that
    CHECK_EQ(got, Paint::SlotColor(pal, 3, nullptr, 0, 2, 0xFFFF1000));
    // with one free spare, slot 1 (moved first) takes it and slot 2 falls back
    const uint32_t sp[1] = { 0xFF00FF00 };
    CHECK_EQ(Paint::SlotColor(pal, 3, sp, 1, 1, 0xFFFF1000), 0xFF00FF00u);
    CHECK(Paint::SlotColor(pal, 3, sp, 1, 2, 0xFFFF1000) != 0xFF00FF00u);
}

TEST(paint_extra_wheel_slot) {
    CHECK_EQ(Paint::TexHash("DUMMY_WHEEL1"), 0xBD97DD90u);   // the hash in CARS\TEXTURES.BIN
    CHECK_EQ(Paint::TexHash("DUMMY_SKIN1"), 0x530B82B0u);
    for (int n = 5; n <= 16; ++n) {
        char name[16]; snprintf(name, sizeof(name), "DUMMY_WHEEL%d", n);
        CHECK_EQ(Paint::ExtraWheelSlot(Paint::TexHash(name)), n);
        CHECK_EQ(Paint::ExtraSkinSlot(Paint::TexHash(name)), 0);
    }
    for (int n = 1; n <= 4; ++n) {   // the game's own: never copied
        char name[16]; snprintf(name, sizeof(name), "DUMMY_WHEEL%d", n);
        CHECK_EQ(Paint::ExtraWheelSlot(Paint::TexHash(name)), 0);
    }
    CHECK_EQ(Paint::ExtraWheelSlot(Paint::TexHash("DUMMY_WHEEL17")), 0);
    CHECK_EQ(Paint::ExtraWheelSlot(Paint::TexHash("DUMMY_SKIN5")), 0);
    CHECK_EQ(Paint::ExtraWheelSlot(0), 0);
    CHECK_EQ(Paint::WheelHash(1), 0xBD97DD90u);
    CHECK_EQ(Paint::WheelHash(0), 0u);
    CHECK_EQ(Paint::WheelHash(17), 0u);
    CHECK_EQ(Paint::WheelHash(16), Paint::TexHash("DUMMY_WHEEL16"));
}

TEST(paint_extra_skin_slot) {
    CHECK_EQ(Paint::SkinHash(1), 0x530B82B0u);               // the hash in CARS\TEXTURES.BIN
    for (int n = 13; n <= 16; ++n) {                         // not in the game: copies of DUMMY_SKIN1
        char name[16]; snprintf(name, sizeof(name), "DUMMY_SKIN%d", n);
        CHECK_EQ(Paint::SkinHash(n), Paint::TexHash(name));
        CHECK_EQ(Paint::ExtraSkinSlot(Paint::TexHash(name)), n);
        CHECK_EQ(Paint::ExtraWheelSlot(Paint::TexHash(name)), 0);
    }
    for (int n = 1; n <= 12; ++n) {                          // the game's own: never copied
        char name[16]; snprintf(name, sizeof(name), "DUMMY_SKIN%d", n);
        CHECK_EQ(Paint::ExtraSkinSlot(Paint::TexHash(name)), 0);
    }
    CHECK_EQ(Paint::ExtraSkinSlot(Paint::TexHash("DUMMY_SKIN17")), 0);
    CHECK_EQ(Paint::ExtraSkinSlot(Paint::TexHash("DUMMY_WHEEL13")), 0);
    CHECK_EQ(Paint::ExtraSkinSlot(0), 0);
    CHECK_EQ(Paint::SkinHash(0), 0u);
    CHECK_EQ(Paint::SkinHash(17), 0u);
}
