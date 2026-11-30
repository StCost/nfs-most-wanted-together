// Story / boss movies in co-op (src/storyutil.h): the client must play a beaten rival's
// video itself. Shared skip, watch-along and leftover SkipIntro/SKIPMOVIES must not eat it.
#include "mwt_test.h"
#include "../src/storyutil.h"
#include "../src/togetherutil.h"

using namespace StorySync;
using TogetherUtil::WidescreenFixLine;
using TogetherUtil::PatchWidescreenFixIniText;

TEST(story_blacklist_movie_is_played_by_each_career) {
    CHECK(IsBlacklistRivalMovie("blacklist_10"));
    CHECK(IsStoryMovieName("blacklist_10"));
    CHECK(IsStoryMovieName("storyfmv_pin11"));
    CHECK(!IsBlacklistRivalMovie("storyfmv_pin11"));
    // watch-along / world hold never take a blacklist rival movie
    CHECK(!MayWatchAlong(2, true, false, true, false, false));
    CHECK(MayWatchAlong(2, false, false, true, false, false));
    CHECK(!MayWatchAlong(1, false, false, true, false, false));
    CHECK(!MayHoldWorldForPeer(true, false, true, true, false, false));
    CHECK(MayHoldWorldForPeer(true, false, true, false, false, false));
    CHECK(!MayHoldWorldForPeer(true, true, true, false, false, false));
}

TEST(story_skipmovies_and_wsf_skipintro_are_cleared) {
    CHECK(ShouldClearSkipMovies(true, false));
    CHECK(ShouldClearSkipMovies(false, true));
    CHECK(ShouldClearSkipMovies(true, true));
    CHECK(!ShouldClearSkipMovies(false, false));
    std::string ini = "[MISC]\r\nSkipIntro = 1 ; skips all movies\r\nFOV = 1\r\n";
    CHECK(PatchWidescreenFixIniText(ini));
    CHECK(ini.find("SkipIntro = 0") != std::string::npos);
    CHECK(ini.find("FOV = 1") != std::string::npos);
    CHECK(!PatchWidescreenFixIniText(ini));   // already 0
}

TEST(story_career_movie_retries_if_it_ends_immediately) {
    using MC = MovieClose;
    CHECK(ShouldRetryCareerMovie(0, MC::MovieDone, false, false, false));
    CHECK(ShouldRetryCareerMovie(400, MC::MovieDone, false, false, false));
    CHECK(!ShouldRetryCareerMovie(2000, MC::MovieDone, false, false, false));
    CHECK(!ShouldRetryCareerMovie(0, MC::Skipped, false, false, false));
    CHECK(!ShouldRetryCareerMovie(0, MC::MovieDone, true, false, false));    // SKIPMOVIES still on
    CHECK(!ShouldRetryCareerMovie(0, MC::MovieDone, false, true, false));    // already retried
    CHECK(!ShouldRetryCareerMovie(0, MC::MovieDone, false, false, true));    // player voted skip
    CHECK(QuietStreamerForMovie(true));
    CHECK(!QuietStreamerForMovie(false));
}

TEST(story_other_player_finishing_does_not_auto_skip_ours) {
    const uint32_t movie = 0x11223344u;
    // both on the same movie, no votes yet: our skip button is held
    CHECK(!AllowSkipButton(true, true, movie, movie, 0, 0));
    // both voted / force-skip agreed
    CHECK(AllowSkipButton(true, true, movie, movie, movie, 0));
    CHECK(AllowSkipButton(true, true, movie, movie, 0, movie));
    // the other player already left (finished their copy / in SMS): watching alone, do not auto-skip;
    // a local skip button is allowed, but nothing forces one
    CHECK(AllowSkipButton(true, true, movie, 0, 0, 0));
    CHECK(AllowSkipButton(true, true, movie, 0xABCDu, 0, 0));
    CHECK(AllowSkipButton(false, true, movie, movie, 0, 0));
    CHECK(AllowSkipButton(true, false, movie, movie, 0, 0));
}

TEST(story_skip_vote_with_more_players) {
    const uint32_t h = 0x5151u;
    SceneVoter a{ true, h, 0, false }, b{ true, h, 0, false }, gone{ true, 0, 0, false }, bad{ false, h, h, false };
    SceneVoter v1[] = { a };
    CHECK(AnyInScene(h, v1, 1));
    CHECK(!AllVoted(h, v1, 1));
    v1[0].vote = h;
    CHECK(AllVoted(h, v1, 1));
    // three players: one vote is not enough while another is still watching
    SceneVoter v2[] = { { true, h, h, false }, b };
    CHECK(!AllVoted(h, v2, 2));
    CHECK(AnyVoted(h, v2, 2));
    v2[1].vote = h;
    CHECK(AllVoted(h, v2, 2));
    // one not in the scene has no say; one loading into it does
    SceneVoter v3[] = { { true, h, h, false }, gone };
    CHECK(AllVoted(h, v3, 2));
    SceneVoter v4[] = { { true, h, h, false }, { true, 0, 0, true } };
    CHECK(!AllVoted(h, v4, 2));
    // a player who skipped already still shows the vote
    SceneVoter v5[] = { { true, 0, h, false } };
    CHECK(AllVoted(h, v5, 1));
    CHECK(!AllVoted(0, v5, 1));
    // left: everyone out of the scene
    SceneVoter v6[] = { gone, { true, 0x99u, 0, false } };
    CHECK(AllLeft(h, v6, 2, false));
    SceneVoter v7[] = { gone, b };
    CHECK(!AllLeft(h, v7, 2, false));
    SceneVoter v8[] = { gone, bad };
    CHECK(!AllLeft(h, v8, 2, false));
    CHECK(AllLeft(h, v8, 2, true));
    CHECK(!AllLeft(h, v8, 0, true));
    CHECK(!AnyVoted(h, &bad, 1));
}

TEST(story_lead_watcher_with_more_players) {
    using StorySync::Watcher;
    // two players: the one partner, whatever they watch
    Watcher one[] = { { 1, 0x10u, 12, false, false } };
    CHECK_EQ(LeadWatcher(one, 1, -1), 0);
    one[0].scene = 0;
    CHECK_EQ(LeadWatcher(one, 1, 1), -1);
    one[0] = { 1, 0x10u, 12, true, true };                  // gave up, rival intro: still the one shown
    CHECK_EQ(LeadWatcher(one, 1, 1), 0);
    // the player we follow keeps the lead while they watch, else list order
    Watcher w[] = { { 1, 0x10u, 12, false, false }, { 2, 0x20u, 10, false, false }, { 3, 0, 9, false, false } };
    CHECK_EQ(LeadWatcher(w, 3, -1), 0);
    CHECK_EQ(LeadWatcher(w, 3, 2), 1);
    CHECK_EQ(LeadWatcher(w, 3, 3), 0);                      // slot 3 watches nothing
    // one we gave up on, or a rival intro we never hold for, yields to another player's scene
    w[0].gaveUp = true;
    CHECK_EQ(LeadWatcher(w, 3, 1), 1);
    w[0].gaveUp = false; w[0].rivalIntro = true;
    CHECK_EQ(LeadWatcher(w, 3, 1), 1);
    w[1].gaveUp = true;                                     // waiting beats holdable
    CHECK_EQ(LeadWatcher(w, 3, 2), 0);
    CHECK_EQ(LeadWatcher(w, 0, -1), -1);
}
TEST(story_scene_bin_needs_everyone_in_it) {
    using StorySync::Watcher;
    Watcher w[] = { { 1, 0x10u, 12, false, false }, { 2, 0x10u, 10, false, false }, { 3, 0x20u, 5, false, false } };
    CHECK_EQ((int)SceneBin(w, 1, 0x10u), 12);               // two players: the partner's rival
    CHECK_EQ((int)SceneBin(w, 3, 0x10u), 10);               // the furthest career in the scene
    CHECK_EQ((int)SceneBin(w, 3, 0x20u), 5);
    CHECK_EQ((int)SceneBin(w, 3, 0x30u), 0);                // nobody in it
    CHECK_EQ((int)SceneBin(w, 3, 0), 0);
    w[1].bin = 0;                                           // one in it with no known rival: not played
    CHECK_EQ((int)SceneBin(w, 3, 0x10u), 0);
    w[1].bin = 16;
    CHECK_EQ((int)SceneBin(w, 3, 0x10u), 0);
}
