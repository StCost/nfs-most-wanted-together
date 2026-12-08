// Horn (src/hornutil.h): the speedbreaker bind, the volume by distance, on / off decisions.
#include "mwt_test.h"
#include "../src/hornutil.h"

using namespace Horn;

TEST(horn_bind_held) {
    Binding b[3] = { { 3, 1.f }, { GAMEBREAKER_ACTION, 0.f }, { 9, 1.f } };
    CHECK(!BindHeld(b, 3));
    b[1].value = 1.f;
    CHECK(BindHeld(b, 3));
    b[1].value = 5.f;                 // not a button value: ignored
    CHECK(!BindHeld(b, 3));
    CHECK(!BindHeld(nullptr, 0));
}

TEST(horn_volume_by_distance) {
    CHECK_EQ(Volume(0.f), MAX_VOLUME);
    CHECK_EQ(Volume(FULL_VOLUME_M), MAX_VOLUME);
    CHECK_EQ(Volume(SILENT_M), 0);
    CHECK_EQ(Volume(1000.f), 0);
    CHECK_EQ(Volume(-1.f), 0);
    CHECK_EQ(Volume(NAN), 0);
    int prev = MAX_VOLUME;
    for (float d = FULL_VOLUME_M; d < SILENT_M; d += 5.f) { int v = Volume(d); CHECK(v <= prev); CHECK(v >= 0); prev = v; }
    int mid = Volume((FULL_VOLUME_M + SILENT_M) / 2);
    CHECK(mid > MAX_VOLUME / 5 && mid < MAX_VOLUME / 3);   // squared falloff: a quarter at half way
}

TEST(horn_sample_clamped) {
    CHECK_EQ(ClampSample(-3), 0);
    CHECK_EQ(ClampSample(7), 7);
    CHECK_EQ(ClampSample(99), MAX_SAMPLE);
}

TEST(horn_own_and_remote) {
    CHECK(OwnSounds(true, 1000, 0, false));
    CHECK(!OwnSounds(false, 1000, 0, false));
    CHECK(OwnSounds(false, 1000, 1000 - TAP_MS + 1, true));
    CHECK(!OwnSounds(false, 1000, 1000 - TAP_MS, true));
    CHECK(OwnSounds(false, 5, 0xFFFFFFF0u, true));          // tick wrap
    CHECK(RemoteSounds(STATE_BIT, 1000, 900));
    CHECK(!RemoteSounds(0, 1000, 900));
    CHECK(!RemoteSounds(STATE_BIT, 1000, 1000 - STALE_MS));
    CHECK(RemoteSounds(STATE_BIT | 2, 1000, 999));
}

TEST(horn_pending_across_tick_wrap) {
    // idle timers (never set, until = 0) stay idle at any uptime, also past 2^31 ms (24.8 days)
    CHECK(!Pending(false, 0x80000001u, 0));
    CHECK(!Pending(false, 0xC0000000u, 0));
    CHECK(!Pending(false, 1000, 2000));
    // a set timer runs until its time, across 2^31 and across the 2^32 wrap
    CHECK(Pending(true, 0x7FFFFF00u, 0x7FFFFF00u + 1000));
    CHECK(Pending(true, 0x80000100u, 0x7FFFFF00u + 1000));
    CHECK(!Pending(true, 0x7FFFFF00u + 1000, 0x7FFFFF00u + 1000));
    CHECK(Pending(true, 0xFFFFFF00u, 0xFFFFFF00u + 1000));
    CHECK(!Pending(true, 0xFFFFFF00u + 1001, 0xFFFFFF00u + 1000));
}
