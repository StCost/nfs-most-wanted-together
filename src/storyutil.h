#pragma once
#include <cstdint>
#include <cstring>

// Story movies and shared skip / watch-along (src/story.inl). After a Blacklist boss each career
// must play its own rival movie. The other player's progress must not skip or replace it.
namespace StorySync {
    inline bool IsStoryMovieName(const char* s) {
        return s && (!strncmp(s, "blacklist_", 10) || !strncmp(s, "storyfmv_", 9));
    }
    inline bool IsBlacklistRivalMovie(const char* s) { return s && !strncmp(s, "blacklist_", 10); }

    // Watch-along (SyncStoryScenes=2) is only for non-blacklist story FMVs. Each player plays a
    // beaten rival's movie from their own career sequence.
    inline bool MayWatchAlong(int syncStoryScenes, bool isBlacklistMovie, bool justWatched,
                              bool roaming, bool inPursuit, bool alreadyStarted) {
        return syncStoryScenes >= 2 && !isBlacklistMovie && !justWatched && roaming &&
               !inPursuit && !alreadyStarted;
    }

    // Do not hold the world for a Blacklist rival movie: the other player often finishes it first
    // and would otherwise stand frozen in free roam.
    inline bool MayHoldWorldForPeer(bool peerWatching, bool weWatching, bool roaming,
                                    bool isBlacklistMovie, bool justWatched, bool pendingStart) {
        return peerWatching && !weWatching && roaming && !isBlacklistMovie &&
               !justWatched && !pendingStart;
    }

    // Together skips the boot intro itself. A leftover Widescreen Fix SkipIntro=1, or the game's
    // SKIPMOVIES flag it sets, would end every story movie (including the boss video) at once.
    inline bool ShouldClearSkipMovies(bool wsfSkipIntro, bool skipMoviesMemory) {
        return wsfSkipIntro || skipMoviesMemory;
    }

    // StreamAroundPeer uses the track streamer's pool; in-game movies allocate from the same pool
    // once the streamer is idle. Quiet the peer slot for our own career movies too, not only ones
    // we started to watch along, or the movie can fail to open and the career jumps to SMS.
    inline bool QuietStreamerForMovie(bool storyMovieStartingOrPlaying) {
        return storyMovieStartingOrPlaying;
    }

    enum class MovieClose : int { None = 0, MovieDone = 1, Skipped = 2 };

    // If a career story / boss movie ends immediately (the file could not open because the
    // streamer was still busy, or SKIPMOVIES was just cleared), retry once after a short quiet
    // period. Never retry a skip the player asked for, or a second time.
    inline bool ShouldRetryCareerMovie(unsigned elapsedMs, MovieClose close, bool skipMoviesStillOn,
                                       bool alreadyRetried, bool playerVotedSkip) {
        if (alreadyRetried || skipMoviesStillOn || playerVotedSkip) return false;
        if (close != MovieClose::MovieDone) return false;
        return elapsedMs < 1500u;
    }

    // Shared skip: a skip button is only honoured when both voted (or we already agreed to
    // force-skip). The other player having already finished their own copy is not a reason to
    // swallow or auto-skip ours while we did not vote. Watching alone (peer not on this movie)
    // stays vanilla: the local skip goes through.
    inline bool AllowSkipButton(bool syncOn, bool connected, uint32_t localMovie, uint32_t peerMovie,
                                uint32_t peerVote, uint32_t forceSkip) {
        if (!syncOn || !connected) return true;
        if (!localMovie || peerMovie != localMovie) return true;
        if (peerVote == localMovie || forceSkip == localMovie) return true;
        return false;
    }

    // Skip votes with more players (src/nis.inl, story.inl): each other player's scene and vote.
    // loading = on the way into a scene (counts as in it).
    struct SceneVoter { bool valid; uint32_t scene, vote; bool loading; };
    inline bool InScene(uint32_t h, const SceneVoter& v) { return v.valid && h && (v.scene == h || v.loading); }
    inline bool AnyInScene(uint32_t h, const SceneVoter* v, int n) {
        for (int i = 0; i < n; ++i) if (InScene(h, v[i])) return true;
        return false;
    }
    inline bool AnyVoted(uint32_t h, const SceneVoter* v, int n) {
        for (int i = 0; i < n; ++i) if (v[i].valid && h && v[i].vote == h) return true;
        return false;
    }
    // skip: everyone still in the scene voted, and someone voted (one who skipped already keeps
    // advertising the vote for a moment); one not in the scene has no say
    inline bool AllVoted(uint32_t h, const SceneVoter* v, int n) {
        if (!h) return false;
        for (int i = 0; i < n; ++i) if (InScene(h, v[i]) && v[i].vote != h) return false;
        return AnyVoted(h, v, n);
    }
    // everyone left the scene (skipped it); an unknown state is not "left" unless invalidGone
    inline bool AllLeft(uint32_t h, const SceneVoter* v, int n, bool invalidGone) {
        if (n <= 0) return false;
        for (int i = 0; i < n; ++i) {
            if (!v[i].valid) { if (!invalidGone) return false; continue; }
            if (InScene(h, v[i])) return false;
        }
        return true;
    }

    // Story scenes with more players (story.inl). The host follows every other player, a client only
    // the host. One entry per player we follow: their story scene (0 = none), their rival number,
    // whether we stopped waiting for them (safety limit) and whether the scene is a rival intro.
    struct Watcher { int slot; uint32_t scene; uint8_t bin; bool gaveUp; bool rivalIntro; };
    // The player whose scene we follow (-1 = nobody watches). One we still wait for comes first, then
    // a scene we would hold for (not a rival intro); on a tie the one we follow now, then list order.
    inline int LeadWatcher(const Watcher* w, int n, int currentSlot) {
        int best = -1, bestRank = -1;
        for (int i = 0; i < n; ++i) {
            if (!w[i].scene) continue;
            int rank = (w[i].gaveUp ? 0 : 4) + (w[i].rivalIntro ? 0 : 2) + (w[i].slot == currentSlot ? 1 : 0);
            if (rank > bestRank) { best = i; bestRank = rank; }
        }
        return best;
    }
    // The rival number a scene stands for: the furthest career of everyone in it (rival numbers count
    // down), so we only play it once we are that far too. 0 = someone in it has no known rival.
    inline uint8_t SceneBin(const Watcher* w, int n, uint32_t scene) {
        uint8_t best = 0;
        if (!scene) return 0;
        for (int i = 0; i < n; ++i) {
            if (w[i].scene != scene) continue;
            if (w[i].bin < 1 || w[i].bin > 15) return 0;
            if (!best || w[i].bin < best) best = w[i].bin;
        }
        return best;
    }
}
