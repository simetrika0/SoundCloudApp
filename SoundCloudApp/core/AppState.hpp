#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <atomic>
#include <memory>

namespace core {

enum class PlaybackStatus {
    Stopped,
    Buffering,
    Playing,
    Paused,
    Error
};

struct TrackInfo {
    int64_t id = 0;
    int64_t artistId = 0;
    std::string title;
    std::string artist;
    std::string artworkUrl;
    std::string streamUrl;
    std::string transcodingsUrl;
    std::string trackAuthorization;
    double durationSeconds = 0.0;
    int64_t playbackCount = 0;
    std::string permalinkUrl;
};

struct PlaylistInfo {
    int64_t id = 0;
    std::string title;
    std::string artworkUrl;
    int trackCount = 0;
    bool isAlbum = false;
    std::vector<TrackInfo> tracks;
};

struct ArtistProfile {
    int64_t id = 0;
    std::string username;
    std::string fullName;
    std::string avatarUrl;
    std::string bannerUrl;
    std::string city;
    std::string countryCode;
    std::string description;
    int64_t followersCount = 0;
    int64_t followingsCount = 0;
    int64_t trackCount = 0;

    bool isLoading = false;
    bool loaded = false;
    bool isOffline = false;
    std::string errorMessage;

    std::vector<TrackInfo> allTracks;
    std::vector<TrackInfo> popularTracks;
    std::vector<PlaylistInfo> albums;
    std::vector<PlaylistInfo> playlists;
    std::vector<TrackInfo> likedTracks;
};

class AppState {
public:
    static AppState& Get() {
        static AppState state;
        return state;
    }

    std::atomic<PlaybackStatus> playbackStatus{ PlaybackStatus::Stopped };
    std::atomic<float> volume{ 0.75f };
    std::atomic<double> currentPositionSeconds{ 0.0 };
    std::atomic<double> durationSeconds{ 0.0 };
    std::atomic<bool> seekRequested{ false };
    std::atomic<double> seekTargetSeconds{ 0.0 };

    void SetCurrentTrack(const TrackInfo& track) {
        std::lock_guard<std::mutex> lock(m_TrackMutex);
        m_CurrentTrack = track;
        durationSeconds.store(track.durationSeconds);
        currentPositionSeconds.store(0.0);
    }

    TrackInfo GetCurrentTrack() {
        std::lock_guard<std::mutex> lock(m_TrackMutex);
        return m_CurrentTrack;
    }

    void SetSearchResults(const std::vector<TrackInfo>& results) {
        std::lock_guard<std::mutex> lock(m_SearchMutex);
        m_SearchResults = results;
    }

    std::vector<TrackInfo> GetSearchResults() {
        std::lock_guard<std::mutex> lock(m_SearchMutex);
        return m_SearchResults;
    }

    void SetStatusMessage(const std::string& msg) {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        m_StatusMessage = msg;
    }

    std::string GetStatusMessage() {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        return m_StatusMessage;
    }

    void RecordPlayedTrack(const TrackInfo& track) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        int cursor = historyCursor.load();
        if (cursor + 1 < static_cast<int>(playHistory.size())) {
            playHistory.erase(playHistory.begin() + cursor + 1, playHistory.end());
        }
        playHistory.push_back(track);
        historyCursor.store(static_cast<int>(playHistory.size()) - 1);
    }

    void ResetRelatedQueue(const std::vector<TrackInfo>& tracks) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        relatedQueue = tracks;
        relatedIndex.store(0);
    }

    bool TryPopNextRelated(TrackInfo& outTrack) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        size_t idx = relatedIndex.load();
        if (idx >= relatedQueue.size()) {
            return false;
        }
        outTrack = relatedQueue[idx];
        relatedIndex.store(idx + 1);
        return true;
    }

    bool TryStepHistoryForward(TrackInfo& outTrack) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        int cursor = historyCursor.load();
        if (cursor + 1 >= static_cast<int>(playHistory.size())) {
            return false;
        }
        ++cursor;
        historyCursor.store(cursor);
        outTrack = playHistory[cursor];
        return true;
    }

    bool TryStepHistoryBackward(TrackInfo& outTrack) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        int cursor = historyCursor.load();
        if (cursor <= 0 || cursor >= static_cast<int>(playHistory.size())) {
            return false;
        }
        --cursor;
        historyCursor.store(cursor);
        outTrack = playHistory[cursor];
        return true;
    }

    bool TryGetCurrentHistoryTrack(TrackInfo& outTrack) const {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        int cursor = historyCursor.load();
        if (cursor < 0 || cursor >= static_cast<int>(playHistory.size())) {
            return false;
        }
        outTrack = playHistory[cursor];
        return true;
    }

    bool IsRelatedQueueEmpty() const {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        return relatedIndex.load() >= relatedQueue.size();
    }

    std::vector<TrackInfo> PeekNextInQueue(size_t maxItems = 6) const {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        std::vector<TrackInfo> upcoming;
        int cursor = historyCursor.load();
        for (int i = cursor + 1; i < static_cast<int>(playHistory.size()) && upcoming.size() < maxItems; ++i) {
            upcoming.push_back(playHistory[i]);
        }
        size_t rIdx = relatedIndex.load();
        for (size_t i = rIdx; i < relatedQueue.size() && upcoming.size() < maxItems; ++i) {
            upcoming.push_back(relatedQueue[i]);
        }
        return upcoming;
    }

    void SetRepeatEnabled(bool enabled) {
        repeatEnabled.store(enabled);
    }

    bool IsRepeatEnabled() const {
        return repeatEnabled.load();
    }

    void SetArtistProfile(const ArtistProfile& profile) {
        std::lock_guard<std::mutex> lock(m_ArtistMutex);
        m_ArtistProfiles[profile.id] = profile;
    }

    ArtistProfile GetArtistProfile(int64_t artistId) {
        std::lock_guard<std::mutex> lock(m_ArtistMutex);
        auto it = m_ArtistProfiles.find(artistId);
        if (it != m_ArtistProfiles.end()) {
            return it->second;
        }
        return ArtistProfile{};
    }

    void LoadLikedSongs();
    bool ToggleLikeTrack(const TrackInfo& track);
    void UpdateTrackPermalink(int64_t trackId, const std::string& permalinkUrl);
    bool IsTrackLiked(int64_t trackId) const;
    std::vector<TrackInfo> GetLikedSongs() const;

    void LoadSettings();
    void SaveSettingsAsync();

    void SetOfflineCacheEnabled(bool enabled) { offlineCacheEnabled.store(enabled); SaveSettingsAsync(); }
    bool IsOfflineCacheEnabled() const { return offlineCacheEnabled.load(); }

    void SetDiscordEnabled(bool enabled) { discordEnabled.store(enabled); SaveSettingsAsync(); }
    bool IsDiscordEnabled() const { return discordEnabled.load(); }

    void SetHideConsole(bool hide) { hideConsole.store(hide); SaveSettingsAsync(); }
    bool IsHideConsole() const { return hideConsole.load(); }

    std::wstring GetOfflineTrackPath(int64_t trackId) const;
    bool HasOfflineTrack(int64_t trackId) const;
    bool SaveOfflineTrackPackage(const TrackInfo& track,
                                 const std::vector<uint8_t>& rawImage,
                                 const std::vector<uint8_t>& rawAudio);
    bool LoadOfflineTrackAudio(int64_t trackId, std::vector<uint8_t>& outAudio) const;
    bool TryReadOfflineArtwork(const std::string& artworkUrl, std::vector<uint8_t>& outImage) const;
    void GetOfflineCacheStats(size_t& outTrackCount, uint64_t& outTotalBytes) const;
    void ClearOfflineCache();

    std::atomic<bool> isSearching{ false };
    std::atomic<bool> isBufferingStream{ false };
    std::atomic<bool> isOffline{ false };
    std::atomic<bool> offlineCacheEnabled{ false };
    std::atomic<bool> discordEnabled{ true };
    std::atomic<bool> hideConsole{ false };

private:
    std::mutex m_TrackMutex;
    TrackInfo m_CurrentTrack;
    mutable std::mutex m_QueueMutex;
    std::vector<TrackInfo> relatedQueue;
    std::atomic<size_t> relatedIndex{ 0 };
    std::vector<TrackInfo> playHistory;
    std::atomic<int> historyCursor{ -1 };
    std::atomic<bool> repeatEnabled{ false };

    std::mutex m_SearchMutex;
    std::vector<TrackInfo> m_SearchResults;

    std::mutex m_StatusMutex;
    std::string m_StatusMessage{ "Ready" };

    std::mutex m_ArtistMutex;
    std::unordered_map<int64_t, ArtistProfile> m_ArtistProfiles;

    mutable std::mutex m_LikedMutex;
    std::vector<TrackInfo> m_LikedSongs;
    std::unordered_set<int64_t> m_LikedIds;
    std::unordered_map<std::string, int64_t> m_ArtworkToTrackId;
    std::atomic<uint64_t> m_LikedSaveGen{ 0 };
    std::atomic<uint64_t> m_SettingsSaveGen{ 0 };
};

}
