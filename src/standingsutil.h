#pragma once
// The race HUD's standings list (4 rows): which place each row shows. Rules that don't need the game
// (tests\test_race.cpp); game.cpp asks RowPlace for every row the game fills.
namespace Standings {
    constexpr int kRows = 4;

    // The game shows places 1..4. With 5+ racers and our racer further back, the rows show the leader,
    // then our racer with the places just ahead of and behind it (last place: the two ahead).
    // Anything unknown (no local racer, odd place or count) keeps the game's rows.
    inline int RowPlace(int row, int racers, int localPlace) {
        int game = row + 1;
        if (row < 0 || row >= kRows || racers <= kRows || localPlace <= kRows || localPlace > racers) return game;
        if (row == 0) return 1;
        int first = localPlace - 1;
        if (first + kRows - 2 > racers) first = racers - (kRows - 2);
        return first + row - 1;
    }
}
