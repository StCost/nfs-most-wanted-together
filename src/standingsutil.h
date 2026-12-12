#pragma once
// The race HUD's standings list (the game's 4 rows and our copies): which place each row shows. Rules that don't need the game
// (tests\test_race.cpp); game.cpp asks RowPlace for every row the game fills.
namespace Standings {
    constexpr int kRows = 4;        // the game's own rows
    constexpr int kMaxRows = 12;    // with our copies of the rows (LeaderBoardGroup copied twice)

    // The rows show places 1..rows. With more racers and our racer further back, they show the leader,
    // then our racer with the places just ahead of and behind it (last place: the ones ahead).
    // Anything unknown (no local racer, odd place or count) keeps the plain places.
    inline int RowPlace(int row, int racers, int localPlace, int rows = kRows) {
        int game = row + 1;
        if (rows < 2 || row < 0 || row >= rows || racers <= rows || localPlace <= rows || localPlace > racers) return game;
        if (row == 0) return 1;
        int first = localPlace - (rows - 2) / 2;
        if (first + rows - 2 > racers) first = racers - (rows - 2);
        return first + row - 1;
    }

    // The gap the game's rows show in their second mode (every 90 frames, LeaderBoard Update 0x58C160): how far a
    // racer is ahead (+) or behind (-) our racer, in metres - the difference of the two racers' race percent of the
    // race's length (0x58C3A2). The sign: ahead or level is '+'.
    inline float GapMetres(float pct, float ourPct, float raceLength) {
        return (pct - ourPct) * 0.01f * raceLength;
    }

    // A speed trap race (race type 5): the rows' second mode shows the racer's point total instead - the sum of
    // its speeds at the traps, kept in km/h. Without the metric setting the game turns it into mph in two steps
    // (0x58C346: x 0.27778 to m/s, x 2.23699 to mph).
    constexpr int kTypeSpeedTrap = 5;
    inline float TrapSpeedShown(float points, bool metric) {
        return metric ? points : points * 0.27778f * 2.23699f;
    }

    // Room for more rows under the game's 4 (race HUD, 640x480 units, +y down): the list ends at listBottom,
    // then the info panels (lap / time) sit under it, above the tach (floorY). Each extra row is rowH high.
    // The panels may move down together (a hidden one doesn't count). How many of `want` extra rows fit,
    // and how far the panels move for them (*shift).
    struct Panel { float top, bottom; bool visible; };
    inline int ExtraRowsFit(float listBottom, const Panel* p, int n, float floorY, float rowH, float margin,
                            int want, float* shift) {
        *shift = 0.f;
        float top = 0.f, bottom = 0.f; bool any = false;
        for (int i = 0; i < n; ++i) {
            if (!p[i].visible) continue;
            if (!any || p[i].top < top) top = p[i].top;
            if (!any || p[i].bottom > bottom) bottom = p[i].bottom;
            any = true;
        }
        for (int k = want; k > 0; --k) {
            float end = listBottom + k * rowH + margin;      // the rows' bottom and the gap under them
            if (!any) { if (end <= floorY) return k; continue; }
            float s = end > top ? end - top : 0.f;
            if (bottom + s <= floorY - margin) { *shift = s; return k; }
        }
        return 0;
    }
}
