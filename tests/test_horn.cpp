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
    CHECK_EQ(HORN_VOLUME, MAX_VOLUME / 2);
    CHECK_EQ(Volume(0.f), HORN_VOLUME);
    CHECK_EQ(Volume(FULL_VOLUME_M), HORN_VOLUME);
    CHECK_EQ(Volume(SILENT_M), 0);
    CHECK_EQ(Volume(1000.f), 0);
    CHECK_EQ(Volume(-1.f), 0);
    CHECK_EQ(Volume(NAN), 0);
    int prev = HORN_VOLUME;
    for (float d = FULL_VOLUME_M; d < SILENT_M; d += 5.f) { int v = Volume(d); CHECK(v <= prev); CHECK(v >= 0); prev = v; }
    int mid = Volume((FULL_VOLUME_M + SILENT_M) / 2);
    CHECK(mid > HORN_VOLUME / 5 && mid < HORN_VOLUME / 3);   // squared falloff: a quarter at half way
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

TEST(horn_envelope_attack_and_release) {
    float g = 0.f;
    g = EnvelopeStep(g, true, 16.f, 30, 150);  CHECK(g > 0.5f && g < 0.55f);   // one 60 Hz frame of a 30 ms attack
    g = EnvelopeStep(g, true, 16.f, 30, 150);  CHECK_EQ(g, 1.f);                // full by the 2nd frame
    g = EnvelopeStep(g, true, 16.f, 30, 150);  CHECK_EQ(g, 1.f);
    int frames = 0;
    while (g > 0.f && frames < 100) { g = EnvelopeStep(g, false, 16.f, 30, 150); ++frames; }
    CHECK_EQ(frames, 10);                                                         // 150 ms = 10 frames of 16 ms
    CHECK_EQ(EnvelopeStep(0.3f, true, 16.f, 0, 150), 1.f);                        // 0 = instant
    CHECK_EQ(EnvelopeStep(0.7f, false, 16.f, 30, 0), 0.f);
    CHECK_EQ(EnvelopeStep(0.5f, true, -5.f, 30, 150), 0.5f);                      // time never runs back
    volatile float zero = 0.f;
    CHECK_EQ(EnvelopeStep(zero / zero, false, 16.f, 30, 150), 0.f);               // NaN gain: silent
}

TEST(horn_envelope_volume) {
    CHECK_EQ(EnvelopeVolume(MAX_VOLUME, 1.f), MAX_VOLUME);
    CHECK_EQ(EnvelopeVolume(MAX_VOLUME, 0.f), 0);
    CHECK_EQ(EnvelopeVolume(MAX_VOLUME, 0.5f), 16384);
    CHECK_EQ(EnvelopeVolume(100, 0.001f), 1);                                     // still sounding: never 0
    CHECK_EQ(EnvelopeVolume(0, 1.f), 0);
    CHECK_EQ(ClampEnvelopeMs(-1, ATTACK_MS), ATTACK_MS);
    CHECK_EQ(ClampEnvelopeMs(5000, ATTACK_MS), MAX_ENVELOPE_MS);
    CHECK_EQ(ClampEnvelopeMs(0, ATTACK_MS), 0);
}

TEST(horn_envelope_starts_near_silence) {
    CHECK_EQ(EnvelopeStart(0.f, false, true), START_GAIN);                        // a new voice: almost silent
    CHECK(EnvelopeVolume(MAX_VOLUME, START_GAIN) < 100);
    CHECK_EQ(EnvelopeStart(0.4f, true, true), -1.f);                              // already sounding: the attack goes on
    CHECK_EQ(EnvelopeStart(0.f, false, false), -1.f);                             // not wanted: nothing starts
    CHECK_EQ(EnvelopeStart(0.6f, false, true), -1.f);                             // (a failed start keeps its gain)
    CHECK_EQ(EnvelopeStart(0.f, false, true, 0), 1.f);                            // HornAttackMs=0: full at once
}

TEST(horn_azimuth_direction) {
    using namespace Horn;
    const float f[3] = { 0, 0, 1 }, r[3] = { 1, 0, 0 };
    const float ahead[3] = { 0, 0, 20 }, right[3] = { 30, 0, 0 }, left[3] = { -30, 0, 0 }, behind[3] = { 0, 0, -40 };
    const float above[3] = { 0, 5, 0 }, none[3] = { 0, 0, 0 };
    CHECK_EQ(Azimuth(f, r, ahead), 0);
    CHECK_EQ(Azimuth(f, r, right), 0x4000);            // a quarter turn
    CHECK_EQ(Azimuth(f, r, left), 0xC000);
    CHECK_EQ(Azimuth(f, r, behind), 0x8000);
    CHECK_EQ(Azimuth(f, r, right, -1), 0xC000);        // the other way round
    CHECK_EQ(Azimuth(f, r, above), 0);                 // straight above / on us: ahead
    CHECK_EQ(Azimuth(f, r, none), 0);
    float diag[3] = { 10, 0, 10 };
    CHECK_EQ(Azimuth(f, r, diag), 0x2000);
    CHECK(BearingDeg(f, r, right) > 89.f && BearingDeg(f, r, right) < 91.f);
    CHECK(BearingDeg(f, r, left) < -89.f);
}
