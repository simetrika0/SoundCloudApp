#pragma once

#include "../core/AppState.hpp"
#include "../audio/HlsDecoder.hpp"
#include "../audio/AudioEngine.hpp"
#include "HttpClient.hpp"
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <functional>
#include <nlohmann/json.hpp>

namespace soundcloud {

class SoundCloudClient {
public:
    SoundCloudClient(audio::HlsDecoder& decoder, audio::AudioEngine& audioEngine);
    ~SoundCloudClient();

    void SearchTracksAsync(const std::string& query);

    void PlayTrackAsync(const core::TrackInfo& track);
    void CacheTrackOfflineAsync(const core::TrackInfo& track);
    void PlayNextTrack();
    void PlayPreviousTrack();
    void FetchArtistProfileAsync(int64_t artistId, const std::string& artistName);
    std::vector<core::TrackInfo> FetchRelatedTracks(const core::TrackInfo& track);
    core::TrackInfo ParseTrackItem(const nlohmann::json& item);

    bool RefreshClientId();

    void CancelCurrentOperation();

private:
    void SearchWorker(const std::string query);
    void StreamWorker(core::TrackInfo track);
    void ArtistProfileWorker(int64_t artistId, std::string artistName);

    bool ResolveAndDownloadStream(const core::TrackInfo& track, std::vector<uint8_t>& outAudioData);

    audio::HlsDecoder& m_Decoder;
    audio::AudioEngine& m_AudioEngine;

    std::thread m_SearchThread;
    std::thread m_StreamThread;

    std::atomic<bool> m_CancelRequested{ false };
};

}
